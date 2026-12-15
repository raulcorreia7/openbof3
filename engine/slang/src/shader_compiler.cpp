#include <engine/slang/shader_compiler.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace engine::slang {

namespace {

constexpr void fnv_mix_u64(u64& h, u64 v) noexcept {
    for (u32 i = 0; i < 8u; ++i) {
        h ^= static_cast<u8>((v >> (i * 8u)) & 0xFFu);
        h *= 1099511628211ULL;
    }
}

[[nodiscard]] Str hash_to_hex(u64 h) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << h;
    return oss.str();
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

} // namespace

ShaderCache::ShaderCache(Str cache_dir) : cache_dir_(std::move(cache_dir)) {
    if (!cache_dir_.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(cache_dir_, ec);
    }
}

u64 ShaderCache::compute_content_hash(const ShaderCompileRequest& req) noexcept {
    u64 h = 14695981039346656037ULL;
    fnv_mix_u64(h, req.shader_id.hash);
    fnv_mix_u64(h, core::hash_str64(req.entry_point));
    fnv_mix_u64(h, core::hash_str64(req.source_code));
    fnv_mix_u64(h, static_cast<u64>(req.target));
    return h;
}

Expected<CompiledShader, Str> ShaderCache::compile_or_load(const ShaderCompileRequest& req) {
    if (req.target != ShaderTarget::NullIR) {
        return std::unexpected(
            Str("SpirV/Dxil compilation requires real shader compiler backend (not enabled in NullIR headless seam)"));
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
    if (!cache_dir_.empty()) {
        const std::filesystem::path pso_path = std::filesystem::path(cache_dir_) / (hash_to_hex(hash) + ".pso");
        std::error_code ec;
        if (std::filesystem::exists(pso_path, ec)) {
            std::ifstream ifs(pso_path, std::ios::binary | std::ios::ate);
            if (ifs) {
                const auto file_size = ifs.tellg();
                if (file_size > 0) {
                    ifs.seekg(0, std::ios::beg);
                    std::vector<byte> blob(static_cast<usize>(file_size));
                    if (ifs.read(reinterpret_cast<char*>(blob.data()), file_size)) {
                        ++cache_hit_count_;
                        CompiledShader out{req.shader_id, hash, req.target, std::move(blob), true};
                        memory_cache_.emplace(hash, out);
                        if (!req.source_path.empty()) {
                            hashes_by_path_[req.source_path].push_back(hash);
                        }
                        return out;
                    }
                }
            }
        }
    }

    // 3. Cache miss -> compile deterministic shader IR bundle and persist to disk cache
    ++compile_count_;
    std::vector<byte> blob = build_deterministic_ir_blob(req, hash);

    if (!cache_dir_.empty()) {
        const std::filesystem::path pso_path = std::filesystem::path(cache_dir_) / (hash_to_hex(hash) + ".pso");
        std::ofstream ofs(pso_path, std::ios::binary | std::ios::trunc);
        if (ofs) {
            ofs.write(reinterpret_cast<const char*>(blob.data()), static_cast<std::streamsize>(blob.size()));
        }
    }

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
