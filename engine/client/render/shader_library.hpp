#pragma once

// Embedded built-in GLSL shader library with optional dev-directory and VFS overrides.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs_overlay.hpp>

namespace client {

using core::Opt;
using core::Str;
using core::StrView;
using core::usize;

inline constexpr usize kMaxShaderOverrideBytes = usize{1024} * usize{1024};

struct ShaderResolveRequest {
    StrView key;
    StrView dev_override_dir;
    const io::Vfs* vfs = nullptr;
    StrView fallback_source;
};

struct ShaderResolveResult {
    Str path;
    Str source;
    bool overridden = false;
};

[[nodiscard]] Opt<StrView> FindEmbeddedShader(StrView key) noexcept;
[[nodiscard]] usize EmbeddedShaderCount() noexcept;
[[nodiscard]] bool ResolveShaderSource(const ShaderResolveRequest& request, ShaderResolveResult& out,
                                       Str* error_out = nullptr);

} // namespace client
