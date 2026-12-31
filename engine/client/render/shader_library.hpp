#pragma once

// Embedded built-in GLSL shader library with optional dev-directory and VFS overrides.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/overlay.hpp>

#include <limits>
#include <vector>

namespace client {

using core::Expected;
using core::f32;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kMaxShaderOverrideBytes = std::numeric_limits<usize>::max();
inline constexpr usize kMaxPostPassCount = std::numeric_limits<usize>::max();
inline constexpr f32 kMaxSinglePostPassBudgetMs = 2.0f;
inline constexpr f32 kMaxPostPassTotalBudgetMs = 4.0f;
inline constexpr u32 kMaxPostPassRenderTargets = 8u;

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

enum class PostPassValidationError : u8 {
    None = 0,
    NotFound,
    ParseFailed,
    InvalidPassId,
    DuplicatePassId,
    InvalidShaderPath,
    MissingAnchor,
    DependencyCycle,
    BudgetExceeded,
    IoFailed,
};

struct PostPassEntry {
    Str id;
    Str shader;
    Str anchor;
    Str before;
    f32 budget_ms = 0.0f;
    u32 render_targets = 1u;
};

struct PostPassManifest {
    Str path;
    std::vector<PostPassEntry> ordered_passes;
    f32 total_budget_ms = 0.0f;
    u32 total_render_targets = 0u;
};

[[nodiscard]] Opt<StrView> FindEmbeddedShader(StrView key) noexcept;
[[nodiscard]] usize EmbeddedShaderCount() noexcept;
[[nodiscard]] bool ResolveShaderSource(const ShaderResolveRequest& request, ShaderResolveResult& out,
                                       Str* error_out = nullptr);

[[nodiscard]] bool IsKnownPostPassAnchor(StrView anchor) noexcept;
[[nodiscard]] Expected<PostPassManifest, PostPassValidationError>
ParseAndValidatePostPassToml(StrView toml_text, Span<const StrView> extra_anchors = {}, Str* error_out = nullptr);
[[nodiscard]] Expected<PostPassManifest, PostPassValidationError>
LoadValidatedPostPassManifest(const io::Vfs& vfs, StrView key = "post_pass.toml",
                              Span<const StrView> extra_anchors = {}, Str* error_out = nullptr);

} // namespace client
