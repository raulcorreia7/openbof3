#include <engine/core/hash.hpp>
#include <engine/core/utf8.hpp>
#include <engine/rhi/shader_compiler.hpp>

#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <shaderc/shaderc.hpp>

namespace rhi {

namespace {

constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u32 kShaderCacheFormatVersion = 3u;
constexpr usize kU64HexDigits = 16u;
constexpr u64 kNibbleMask = 0xFu;
constexpr u32 kBitsPerHexDigit = 4u;
constexpr usize kSpirvHeaderWordCount = 5u;
constexpr usize kIrBlobHeaderU32Count = 4;
constexpr u32 kSpvVersionShiftBits = 32u;
std::atomic<u64> g_tmp_counter{1u};

constexpr void FnvMixU64(u64& h, u64 v) noexcept {
    h = core::Fnv1a64MixU64(h, v);
}

[[nodiscard]] Str HashToHex(u64 h) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::array<char, kU64HexDigits> buf{};
    for (usize i = 0; i < kU64HexDigits; ++i) {
        buf[(kU64HexDigits - 1u) - i] = kHex[h & kNibbleMask];
        h >>= kBitsPerHexDigit;
    }
    return {buf.data(), buf.size()};
}

[[nodiscard]] shaderc_shader_kind ToShadercKind(ShaderStage stage) noexcept {
    switch (stage) {
    case ShaderStage::Vertex:
        return shaderc_vertex_shader;
    case ShaderStage::Fragment:
        return shaderc_fragment_shader;
    case ShaderStage::Compute:
        return shaderc_compute_shader;
    }
    return shaderc_vertex_shader;
}

[[nodiscard]] Expected<std::vector<byte>, Str> CompileGlslToSpirv(shaderc::Compiler& compiler,
                                                                  const ShaderCompileRequest& req) {
    if (!compiler.IsValid()) {
        return std::unexpected(Str("shaderc::Compiler failed to initialize"));
    }

    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_1);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);

    const Str input_name = req.source_path.empty() ? Str("inline.glsl") : req.source_path;
    const Str entry = req.entry_point.empty() ? Str("main") : req.entry_point;

    const shaderc::SpvCompilationResult result =
        compiler.CompileGlslToSpv(req.source_code.data(), req.source_code.size(), ToShadercKind(req.stage),
                                  input_name.c_str(), entry.c_str(), options);

    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        return std::unexpected(Str("shaderc SPIR-V compile failed: ") + result.GetErrorMessage());
    }

    const auto* begin = result.cbegin();
    const auto* end = result.cend();
    const auto word_count = static_cast<usize>(end - begin);
    if (word_count < kSpirvHeaderWordCount) {
        return std::unexpected(Str("shaderc produced truncated SPIR-V module"));
    }
    if (begin[0] != kSpirvMagic) {
        return std::unexpected(Str("shaderc output missing SPIR-V magic 0x07230203"));
    }

    std::vector<byte> blob(word_count * sizeof(u32));
    std::memcpy(blob.data(), begin, blob.size());
    return blob;
}

[[nodiscard]] std::vector<byte> BuildDeterministicIrBlob(const ShaderCompileRequest& req, u64 hash) {
    // Deterministic shader bundle envelope (magic + target + content_hash + entry_point + source payload).
    static constexpr u32 kMagic = 0x534C4952u; // "SLIR"
    const u32 target_u32 = static_cast<u32>(req.target);
    const u32 entry_len = static_cast<u32>(req.entry_point.size());
    const u32 src_len = static_cast<u32>(req.source_code.size());

    std::vector<byte> blob(sizeof(u32) * kIrBlobHeaderU32Count + sizeof(u64) + entry_len + src_len);
    usize pos = 0;
    auto write_pod = [&](const auto& v) {
        std::memcpy(blob.data() + pos, &v, sizeof(v));
        pos += sizeof(v);
    };

    write_pod(kMagic);
    write_pod(target_u32);
    write_pod(hash);
    write_pod(entry_len);
    write_pod(src_len);
    if (entry_len > 0) {
        std::memcpy(blob.data() + pos, req.entry_point.data(), entry_len);
        pos += entry_len;
    }
    if (src_len > 0) {
        std::memcpy(blob.data() + pos, req.source_code.data(), src_len);
    }
    return blob;
}

[[nodiscard]] Opt<std::vector<byte>> ReadDiskCache(StrView cache_dir, u64 hash) {
    if (cache_dir.empty()) return std::nullopt;
    const std::filesystem::path dir = core::PathFromUtf8(cache_dir);
    if (dir.empty()) return std::nullopt;
    const std::filesystem::path pso_path = dir / (HashToHex(hash) + ".pso");
    std::error_code ec;
    if (!std::filesystem::exists(pso_path, ec)) return std::nullopt;

    std::ifstream ifs(pso_path, std::ios::binary | std::ios::ate);
    if (!ifs) return std::nullopt;
    const auto file_size = ifs.tellg();
    if (file_size <= 0) return std::nullopt;

    ifs.seekg(0, std::ios::beg);
    std::vector<byte> blob(static_cast<usize>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(blob.data()), file_size)) return std::nullopt;
    return blob;
}

void WriteDiskCacheAtomic(StrView cache_dir, u64 hash, const std::vector<byte>& blob) {
    if (cache_dir.empty()) return;
    const std::filesystem::path dir = core::PathFromUtf8(cache_dir);
    if (dir.empty()) return;
    const Str hex = HashToHex(hash);
    const std::filesystem::path pso_path = dir / (hex + ".pso");
    const u64 seq = g_tmp_counter.fetch_add(1u, std::memory_order_relaxed);
    const std::filesystem::path tmp_path = dir / (hex + ".pso.tmp." + std::to_string(seq));
    bool wrote = false;
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
            ofs.flush();
            wrote = static_cast<bool>(ofs);
        }
    }
    std::error_code ec;
    if (wrote) {
        std::filesystem::rename(tmp_path, pso_path, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
        }
    } else {
        std::filesystem::remove(tmp_path, ec);
    }
}

} // namespace

struct ShaderCache::Impl {
    Str cache_dir;
    io::IFileWatcher* watcher = nullptr;
    std::unique_ptr<shaderc::Compiler> compiler;
    ankerl::unordered_dense::map<u64, CompiledShader> memory_cache;
    ankerl::unordered_dense::map<Str, std::vector<u64>> hashes_by_path;
    u64 compile_count = 0;
    u64 cache_hit_count = 0;
};

ShaderCache::ShaderCache(Str cache_dir) : m_impl(core::MakeHeapBox<Impl>()) {
    m_impl->cache_dir = std::move(cache_dir);
    if (!m_impl->cache_dir.empty()) {
        const std::filesystem::path dir = core::PathFromUtf8(m_impl->cache_dir);
        if (!dir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
        }
    }
}

ShaderCache::~ShaderCache() = default;
ShaderCache::ShaderCache(ShaderCache&&) noexcept = default;
ShaderCache& ShaderCache::operator=(ShaderCache&&) noexcept = default;

StrView ShaderCache::CacheDir() const noexcept {
    return m_impl ? StrView{m_impl->cache_dir} : StrView{};
}

u64 ShaderCache::CompileCount() const noexcept {
    return m_impl ? m_impl->compile_count : 0u;
}

u64 ShaderCache::CacheHitCount() const noexcept {
    return m_impl ? m_impl->cache_hit_count : 0u;
}

u64 ShaderCache::ComputeContentHash(const ShaderCompileRequest& req) noexcept {
    unsigned int spv_version = 0;
    unsigned int spv_revision = 0;
    shaderc_get_spv_version(&spv_version, &spv_revision);

    u64 h = core::kFnv1a64OffsetBasis;
    FnvMixU64(h, kShaderCacheFormatVersion);
    FnvMixU64(h, req.shader_id.hash);
    FnvMixU64(h, core::HashStr64(req.entry_point));
    FnvMixU64(h, core::HashStr64(req.source_code));
    FnvMixU64(h, static_cast<u64>(req.target));
    FnvMixU64(h, static_cast<u64>(req.stage));
    FnvMixU64(h, static_cast<u64>(shaderc_target_env_vulkan));
    FnvMixU64(h, static_cast<u64>(shaderc_env_version_vulkan_1_1));
    FnvMixU64(h, static_cast<u64>(shaderc_optimization_level_performance));
    FnvMixU64(h, (static_cast<u64>(spv_version) << kSpvVersionShiftBits) | static_cast<u64>(spv_revision));
    return h;
}

Expected<CompiledShader, Str> ShaderCache::CompileOrLoad(const ShaderCompileRequest& req) {
    if (req.target == ShaderTarget::Dxil) {
        return std::unexpected(Str("Dxil compilation requires a DXC backend (not enabled)"));
    }
    if (req.source_code.empty()) {
        return std::unexpected(Str("shader source_code is empty"));
    }

    const u64 hash = ComputeContentHash(req);

    // 1. In-memory cache hit
    if (const auto it = m_impl->memory_cache.find(hash); it != m_impl->memory_cache.end()) {
        ++m_impl->cache_hit_count;
        CompiledShader out = it->second;
        out.from_cache = true;
        return out;
    }

    // 2. Disk cache hit (zero compile hitch across cold process restarts!)
    if (auto disk_blob = ReadDiskCache(m_impl->cache_dir, hash)) {
        ++m_impl->cache_hit_count;
        CompiledShader out{req.shader_id, hash, req.target, std::move(*disk_blob), true};
        m_impl->memory_cache.emplace(hash, out);
        if (!req.source_path.empty()) {
            m_impl->hashes_by_path[req.source_path].push_back(hash);
        }
        return out;
    }

    // 3. Cache miss -> compile requested target and persist atomically to disk cache
    std::vector<byte> blob;
    if (req.target == ShaderTarget::SpirV) {
        if (!m_impl->compiler) {
            m_impl->compiler = std::make_unique<shaderc::Compiler>();
        }
        auto compiled = CompileGlslToSpirv(*m_impl->compiler, req);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        blob = std::move(*compiled);
    } else {
        blob = BuildDeterministicIrBlob(req, hash);
    }
    ++m_impl->compile_count;

    WriteDiskCacheAtomic(m_impl->cache_dir, hash, blob);

    CompiledShader out{req.shader_id, hash, req.target, std::move(blob), false};
    m_impl->memory_cache.emplace(hash, out);
    if (!req.source_path.empty()) {
        m_impl->hashes_by_path[req.source_path].push_back(hash);
    }
    return out;
}

void ShaderCache::AttachWatcher(io::IFileWatcher* watcher) noexcept {
    m_impl->watcher = watcher;
}

u32 ShaderCache::PollHotReloads() {
    if (m_impl->watcher == nullptr) return 0;
    const auto events = m_impl->watcher->PollChanges();
    u32 invalidated = 0;
    for (const auto& ev : events) {
        InvalidatePath(ev.path);
        ++invalidated;
    }
    return invalidated;
}

void ShaderCache::InvalidatePath(StrView source_path) {
    const auto it = m_impl->hashes_by_path.find(Str(source_path));
    if (it == m_impl->hashes_by_path.end()) return;
    for (const u64 h : it->second) {
        m_impl->memory_cache.erase(h);
        if (!m_impl->cache_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(m_impl->cache_dir) / (HashToHex(h) + ".pso"), ec);
        }
    }
    m_impl->hashes_by_path.erase(it);
}

void ShaderCache::ClearMemoryCache() {
    m_impl->memory_cache.clear();
}

} // namespace rhi
