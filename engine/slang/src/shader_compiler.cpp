#include <engine/slang/shader_compiler.hpp>
#include <foundation/base/hash.hpp>

#include <array>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <shaderc/shaderc.hpp>

namespace engine::slang {

namespace {

constexpr u32 kSpirvMagic = 0x07230203u;
constexpr u32 kShaderCacheFormatVersion = 2u;
std::atomic<u64> g_tmp_counter{1u};

constexpr void fnv_mix_u64(u64& h, u64 v) noexcept {
    h = foundation::base::fnv1a64_mix_u64(h, v);
}

[[nodiscard]] Str hash_to_hex(u64 h) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::array<char, 16> buf{};
    for (usize i = 0; i < 16u; ++i) {
        buf[15u - i] = kHex[h & 0xFu];
        h >>= 4u;
    }
    return {buf.data(), buf.size()};
}

[[nodiscard]] shaderc_shader_kind to_shaderc_kind(ShaderStage stage) noexcept {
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

[[nodiscard]] Expected<std::vector<byte>, Str> compile_glsl_to_spirv(shaderc::Compiler& compiler,
                                                                     const ShaderCompileRequest& req) {
    if (!compiler.IsValid()) {
        return std::unexpected(Str("shaderc::Compiler failed to initialize"));
    }

    shaderc::CompileOptions options;
    options.SetTargetEnvironment(shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_2);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);

    const Str input_name = req.source_path.empty() ? Str("inline.glsl") : req.source_path;
    const Str entry = req.entry_point.empty() ? Str("main") : req.entry_point;

    const shaderc::SpvCompilationResult result =
        compiler.CompileGlslToSpv(req.source_code.data(), req.source_code.size(), to_shaderc_kind(req.stage),
                                  input_name.c_str(), entry.c_str(), options);

    if (result.GetCompilationStatus() != shaderc_compilation_status_success) {
        return std::unexpected(Str("shaderc SPIR-V compile failed: ") + result.GetErrorMessage());
    }

    const auto* begin = result.cbegin();
    const auto* end = result.cend();
    const auto word_count = static_cast<usize>(end - begin);
    if (word_count < 5u) {
        return std::unexpected(Str("shaderc produced truncated SPIR-V module"));
    }
    if (begin[0] != kSpirvMagic) {
        return std::unexpected(Str("shaderc output missing SPIR-V magic 0x07230203"));
    }

    std::vector<byte> blob(word_count * sizeof(u32));
    std::memcpy(blob.data(), begin, blob.size());
    return blob;
}

[[nodiscard]] std::vector<byte> build_deterministic_ir_blob(const ShaderCompileRequest& req, u64 hash) {
    // Deterministic shader bundle envelope (magic + target + content_hash + entry_point + source payload).
    static constexpr u32 kMagic = 0x534C4952u; // "SLIR"
    const u32 target_u32 = static_cast<u32>(req.target);
    const u32 entry_len = static_cast<u32>(req.entry_point.size());
    const u32 src_len = static_cast<u32>(req.source_code.size());

    std::vector<byte> blob(sizeof(u32) * 4 + sizeof(u64) + entry_len + src_len);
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

[[nodiscard]] Opt<std::vector<byte>> read_disk_cache(StrView cache_dir, u64 hash) {
    if (cache_dir.empty()) return std::nullopt;
    const std::filesystem::path pso_path = std::filesystem::path(cache_dir) / (hash_to_hex(hash) + ".pso");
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

void write_disk_cache_atomic(StrView cache_dir, u64 hash, const std::vector<byte>& blob) {
    if (cache_dir.empty()) return;
    const Str hex = hash_to_hex(hash);
    const std::filesystem::path pso_path = std::filesystem::path(cache_dir) / (hex + ".pso");
    const u64 seq = g_tmp_counter.fetch_add(1u, std::memory_order_relaxed);
    const std::filesystem::path tmp_path = std::filesystem::path(cache_dir) / (hex + ".pso.tmp." + std::to_string(seq));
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

struct ShaderCache::CompilerState {
    shaderc::Compiler compiler;
};

ShaderCache::ShaderCache(Str cache_dir) : cache_dir_(std::move(cache_dir)) {
    if (!cache_dir_.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(cache_dir_, ec);
    }
}

ShaderCache::~ShaderCache() = default;
ShaderCache::ShaderCache(ShaderCache&&) noexcept = default;
ShaderCache& ShaderCache::operator=(ShaderCache&&) noexcept = default;

u64 ShaderCache::compute_content_hash(const ShaderCompileRequest& req) noexcept {
    unsigned int spv_version = 0;
    unsigned int spv_revision = 0;
    shaderc_get_spv_version(&spv_version, &spv_revision);

    u64 h = foundation::base::fnv1a64_offset_basis;
    fnv_mix_u64(h, kShaderCacheFormatVersion);
    fnv_mix_u64(h, req.shader_id.hash);
    fnv_mix_u64(h, core::hash_str64(req.entry_point));
    fnv_mix_u64(h, core::hash_str64(req.source_code));
    fnv_mix_u64(h, static_cast<u64>(req.target));
    fnv_mix_u64(h, static_cast<u64>(req.stage));
    fnv_mix_u64(h, static_cast<u64>(shaderc_target_env_vulkan));
    fnv_mix_u64(h, static_cast<u64>(shaderc_env_version_vulkan_1_2));
    fnv_mix_u64(h, static_cast<u64>(shaderc_optimization_level_performance));
    fnv_mix_u64(h, (static_cast<u64>(spv_version) << 32u) | static_cast<u64>(spv_revision));
    return h;
}

Expected<CompiledShader, Str> ShaderCache::compile_or_load(const ShaderCompileRequest& req) {
    if (req.target == ShaderTarget::Dxil) {
        return std::unexpected(Str("Dxil compilation requires a DXC backend (not enabled)"));
    }
    if (req.source_code.empty()) {
        return std::unexpected(Str("shader source_code is empty"));
    }

    const u64 hash = compute_content_hash(req);

    // 1. In-memory cache hit
    if (const auto it = memory_cache_.find(hash); it != memory_cache_.end()) {
        ++cache_hit_count_;
        CompiledShader out = it->second;
        out.from_cache = true;
        return out;
    }

    // 2. Disk cache hit (zero compile hitch across cold process restarts!)
    if (auto disk_blob = read_disk_cache(cache_dir_, hash)) {
        ++cache_hit_count_;
        CompiledShader out{req.shader_id, hash, req.target, std::move(*disk_blob), true};
        memory_cache_.emplace(hash, out);
        if (!req.source_path.empty()) {
            hashes_by_path_[req.source_path].push_back(hash);
        }
        return out;
    }

    // 3. Cache miss -> compile requested target and persist atomically to disk cache
    std::vector<byte> blob;
    if (req.target == ShaderTarget::SpirV) {
        if (!compiler_) {
            compiler_ = std::make_unique<CompilerState>();
        }
        auto compiled = compile_glsl_to_spirv(compiler_->compiler, req);
        if (!compiled.has_value()) {
            return std::unexpected(compiled.error());
        }
        blob = std::move(*compiled);
    } else {
        blob = build_deterministic_ir_blob(req, hash);
    }
    ++compile_count_;

    write_disk_cache_atomic(cache_dir_, hash, blob);

    CompiledShader out{req.shader_id, hash, req.target, std::move(blob), false};
    memory_cache_.emplace(hash, out);
    if (!req.source_path.empty()) {
        hashes_by_path_[req.source_path].push_back(hash);
    }
    return out;
}

void ShaderCache::attach_watcher(core::IFileWatcher* watcher) noexcept {
    watcher_ = watcher;
}

u32 ShaderCache::poll_hot_reloads() {
    if (watcher_ == nullptr) return 0;
    const auto events = watcher_->poll_changes();
    u32 invalidated = 0;
    for (const auto& ev : events) {
        invalidate_path(ev.path);
        ++invalidated;
    }
    return invalidated;
}

void ShaderCache::invalidate_path(StrView source_path) {
    const auto it = hashes_by_path_.find(Str(source_path));
    if (it == hashes_by_path_.end()) return;
    for (const u64 h : it->second) {
        memory_cache_.erase(h);
        if (!cache_dir_.empty()) {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(cache_dir_) / (hash_to_hex(h) + ".pso"), ec);
        }
    }
    hashes_by_path_.erase(it);
}

void ShaderCache::clear_memory_cache() {
    memory_cache_.clear();
}

} // namespace engine::slang
