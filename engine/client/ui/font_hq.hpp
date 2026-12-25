#pragma once

// Pure CPU 2x Scale2x/EPX pixel glyph upscaler (zero windowing/font-lib dependencies)
// and custom TTF/OTF override header validator + content-hash revision tracker.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace client {

using core::ByteSpan;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;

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
[[nodiscard]] GlyphImageRgba UpscaleGlyphScale2xRgba(Span<const u8> src_rgba, u32 width, u32 height);
[[nodiscard]] GlyphImageAlpha UpscaleGlyphScale2xAlpha(Span<const u8> src_alpha, u32 width, u32 height);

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

[[nodiscard]] FontValidation ValidateFontBytes(ByteSpan bytes);

// Tracks an active custom font override and bumps `revision()` only on real state changes.
class FontOverrideTracker {
public:
    FontOverrideTracker() = default;

    // Validates `font_bytes`, hashes via SHA-256, and activates the override.
    // On failure, leaves the previous valid override untouched.
    bool ApplyOverride(StrView logical_path, ByteSpan font_bytes, Str& out_error);
    bool ClearOverride() noexcept;

    [[nodiscard]] bool HasOverride() const noexcept { return m_format != FontFormat::Invalid; }
    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }
    [[nodiscard]] StrView ActivePath() const noexcept { return m_path; }
    [[nodiscard]] FontFormat ActiveFormat() const noexcept { return m_format; }
    [[nodiscard]] StrView ActiveSha256() const noexcept { return m_sha256; }

private:
    Str m_path;
    Str m_sha256;
    FontFormat m_format = FontFormat::Invalid;
    u64 m_revision = 0u;
};

} // namespace client
