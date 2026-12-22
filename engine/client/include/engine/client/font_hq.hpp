#pragma once

// Pure CPU 2x Scale2x/EPX pixel glyph upscaler (zero windowing/font-lib dependencies)
// and custom TTF/OTF override header validator + content-hash revision tracker.

#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>

#include <vector>

namespace client {

using namespace core;

struct GlyphImageRgba {
    u32 width = 0u;
    u32 height = 0u;
    std::vector<u8> pixels;
};

struct GlyphImageAlpha {
    u32 width = 0u;
    u32 height = 0u;
    std::vector<u8> pixels;
};

// AdvanceMAME Scale2x/EPX 2x edge-smoothing kernel on tightly packed RGBA8 / A8 buffers.
// Returns an empty image if dimensions are zero, overflow, or the source buffer is too small.
[[nodiscard]] GlyphImageRgba upscale_glyph_scale2x_rgba(Span<const u8> src_rgba, u32 width, u32 height);
[[nodiscard]] GlyphImageAlpha upscale_glyph_scale2x_alpha(Span<const u8> src_alpha, u32 width, u32 height);

enum class FontFormat : u8 {
    Invalid = 0,
    TrueType,
    OpenTypeCff,
    TrueTypeCollection,
};

struct FontValidation {
    bool valid = false;
    FontFormat format = FontFormat::Invalid;
    Str error;
};

[[nodiscard]] FontValidation validate_font_bytes(ByteSpan bytes);

// Tracks an active custom font override and bumps `revision()` only on real state changes.
class FontOverrideTracker {
public:
    FontOverrideTracker() = default;

    // Validates `font_bytes`, hashes via SHA-256, and activates the override.
    // On failure, leaves the previous valid override untouched.
    bool apply_override(StrView logical_path, ByteSpan font_bytes, Str& out_error);
    bool clear_override() noexcept;

    [[nodiscard]] bool has_override() const noexcept { return format_ != FontFormat::Invalid; }
    [[nodiscard]] u64 revision() const noexcept { return revision_; }
    [[nodiscard]] StrView active_path() const noexcept { return path_; }
    [[nodiscard]] FontFormat active_format() const noexcept { return format_; }
    [[nodiscard]] StrView active_sha256() const noexcept { return sha256_; }

private:
    Str path_;
    Str sha256_;
    FontFormat format_ = FontFormat::Invalid;
    u64 revision_ = 0u;
};

} // namespace client
