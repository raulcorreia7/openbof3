#pragma once

// Shader compilation, content-hashed PSO disk cache, and hot-reload seam.
// - ShaderTarget::SpirV compiles GLSL 450 via shaderc and Slang 2026 via slangc -> spirv-opt -> spirv-val
//   (falling back cleanly to cached .spv blobs when slangc is absent).
// - ShaderTarget::NullIR ("SLIR" envelope) is a deterministic headless CI test seam ONLY.
// - ShaderTarget::Dxil returns an explicit error until a DXIL backend is wired.

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <vector>

namespace rhi {

using core::byte;
using core::Expected;
using core::Opt;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;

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

enum class ShaderLanguage : u8 {
    Auto = 0,
    Glsl,
    Slang,
};

struct ShaderCompileRequest {
    StrID shader_id{};
    Str source_path{};
    Str source_code{};
    Str entry_point = "main";
    ShaderTarget target = ShaderTarget::NullIR;
    ShaderStage stage = ShaderStage::Vertex;
    ShaderLanguage language = ShaderLanguage::Auto;
    Str include_dir{};
    Str spv_fallback_path{};
};

struct CompiledShader {
    StrID shader_id{};
    u64 content_hash = 0;
    ShaderTarget target = ShaderTarget::NullIR;
    std::vector<byte> ir_blob;
    bool from_cache = false;
};

// Overrides may drop unused inputs, but cannot change a binding or the outputs consumed by later stages.
[[nodiscard]] Expected<void, Str> ValidateShaderOverride(const CompiledShader& original,
                                                         const CompiledShader& candidate);

// Content-hashed shader/PSO disk cache with optional IFileWatcher hot-reload invalidation.
class ShaderCache {
public:
    explicit ShaderCache(Str cache_dir = {});
    ~ShaderCache();

    ShaderCache(const ShaderCache&) = delete;
    ShaderCache& operator=(const ShaderCache&) = delete;
    ShaderCache(ShaderCache&&) noexcept;
    ShaderCache& operator=(ShaderCache&&) noexcept;

    [[nodiscard]] static u64 ComputeContentHash(const ShaderCompileRequest& req) noexcept;

    [[nodiscard]] Expected<CompiledShader, Str> CompileOrLoad(const ShaderCompileRequest& req);

    void AttachWatcher(io::IFileWatcher* watcher) noexcept;
    u32 PollHotReloads();
    void InvalidatePath(StrView source_path);
    void ClearMemoryCache();

    // Optional override for slangc executable path (std::nullopt = auto-discover; empty string = disable slangc).
    void SetSlangCompilerPath(Opt<Str> path);
    [[nodiscard]] bool HasSlangCompiler() const;

    [[nodiscard]] StrView CacheDir() const noexcept;
    [[nodiscard]] u64 CompileCount() const noexcept;
    [[nodiscard]] u64 CacheHitCount() const noexcept;

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

} // namespace rhi
