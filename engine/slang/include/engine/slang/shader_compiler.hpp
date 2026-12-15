#pragma once

// Shader compilation, content-hashed PSO disk cache, and hot-reload seam.
// - ShaderTarget::SpirV compiles real GLSL 450 to Vulkan SPIR-V via shaderc.
// - ShaderTarget::NullIR ("SLIR" envelope) is a deterministic headless CI test seam ONLY.
// - ShaderTarget::Dxil returns an explicit error until a DXIL backend is wired.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <memory>
#include <vector>

namespace engine::slang {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;

enum class ShaderTarget : u8 {
    NullIR = 0,
    SpirV,
    Dxil,
};

enum class ShaderStage : u8 {
    Vertex = 0,
    Fragment,
    Compute,
};

struct ShaderCompileRequest {
    StrId shader_id{};
    Str source_path;
    Str source_code;
    Str entry_point = "main";
    ShaderTarget target = ShaderTarget::NullIR;
    ShaderStage stage = ShaderStage::Vertex;
};

struct CompiledShader {
    StrId shader_id{};
    u64 content_hash = 0;
    ShaderTarget target = ShaderTarget::NullIR;
    std::vector<byte> ir_blob;
    bool from_cache = false;
};

// Content-hashed shader/PSO disk cache with optional IFileWatcher hot-reload invalidation.
class ShaderCache {
public:
    explicit ShaderCache(Str cache_dir = {});
    ~ShaderCache();

    ShaderCache(const ShaderCache&) = delete;
    ShaderCache& operator=(const ShaderCache&) = delete;
    ShaderCache(ShaderCache&&) noexcept;
    ShaderCache& operator=(ShaderCache&&) noexcept;

    [[nodiscard]] static u64 compute_content_hash(const ShaderCompileRequest& req) noexcept;

    [[nodiscard]] Expected<CompiledShader, Str> compile_or_load(const ShaderCompileRequest& req);

    void attach_watcher(core::IFileWatcher* watcher) noexcept;
    u32 poll_hot_reloads();
    void invalidate_path(StrView source_path);
    void clear_memory_cache();

    [[nodiscard]] u64 compile_count() const noexcept { return compile_count_; }
    [[nodiscard]] u64 cache_hit_count() const noexcept { return cache_hit_count_; }

private:
    struct CompilerState;
    Str cache_dir_;
    core::IFileWatcher* watcher_ = nullptr;
    std::unique_ptr<CompilerState> compiler_;
    ankerl::unordered_dense::map<u64, CompiledShader> memory_cache_;
    ankerl::unordered_dense::map<Str, std::vector<u64>> hashes_by_path_;
    u64 compile_count_ = 0;
    u64 cache_hit_count_ = 0;
};

} // namespace engine::slang
