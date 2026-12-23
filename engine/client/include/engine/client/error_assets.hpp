#pragma once

// Procedural fallback textures, sentinel sprite/mesh metadata, and throttled
// missing/corrupt asset warning dispatch with zero steady-state allocations.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <array>
#include <functional>
#include <span>

namespace client {

using core::f32;
using core::StrID;
using core::StrView;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr u32 kErrorTextureSizePx = 16u;
inline constexpr u32 kErrorCheckerCellPx = 4u;
inline constexpr u32 kErrorTextureChannels = 4u;
inline constexpr usize kErrorTextureByteCount =
    static_cast<usize>(kErrorTextureSizePx) * kErrorTextureSizePx * kErrorTextureChannels;
inline constexpr u8 kErrorMagentaR = 255u;
inline constexpr u8 kErrorMagentaG = 0u;
inline constexpr u8 kErrorMagentaB = 255u;
inline constexpr u8 kErrorBlackR = 0u;
inline constexpr u8 kErrorBlackG = 0u;
inline constexpr u8 kErrorBlackB = 0u;
inline constexpr u8 kErrorOpaqueA = 255u;
inline constexpr u32 kDefaultWarningThrottleFrames = 120u;
inline constexpr usize kMaxTrackedWarningPaths = 64u;
inline constexpr usize kErrorMeshVertexCount = 8u;
inline constexpr usize kErrorMeshIndexCount = 36u;
inline constexpr f32 kErrorMeshHalfExtentM = 0.5f;
inline constexpr StrView kErrorTextureKey = "__engine_error_texture__";
inline constexpr StrView kErrorSpriteKey = "__engine_error_sprite__";
inline constexpr StrView kErrorMeshKey = "__engine_error_mesh__";

enum class MissingAssetReason : u8 {
    Missing = 0,
    Corrupt,
    UnsupportedFormat,
    DecodeFailed,
};

[[nodiscard]] StrView MissingAssetReasonName(MissingAssetReason reason) noexcept;

struct ErrorTextureData {
    StrView key = kErrorTextureKey;
    u32 width_px = kErrorTextureSizePx;
    u32 height_px = kErrorTextureSizePx;
    std::array<u8, kErrorTextureByteCount> rgba8{};
};

struct ErrorSpriteMeta {
    StrView key = kErrorSpriteKey;
    u32 width_px = kErrorTextureSizePx;
    u32 height_px = kErrorTextureSizePx;
    f32 u0 = 0.0f;
    f32 v0 = 0.0f;
    f32 u1 = 1.0f;
    f32 v1 = 1.0f;
    bool is_sentinel = true;
};

struct ErrorMeshVertex {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 z = 0.0f;
    f32 u = 0.0f;
    f32 v = 0.0f;
};

struct ErrorMeshMeta {
    StrView key = kErrorMeshKey;
    u32 vertex_count = static_cast<u32>(kErrorMeshVertexCount);
    u32 index_count = static_cast<u32>(kErrorMeshIndexCount);
    f32 half_extent_m = kErrorMeshHalfExtentM;
    std::array<ErrorMeshVertex, kErrorMeshVertexCount> vertices{};
    std::array<u16, kErrorMeshIndexCount> indices{};
    bool is_sentinel = true;
};

struct MissingAssetWarning {
    StrView asset_path;
    MissingAssetReason reason = MissingAssetReason::Missing;
    u64 total_occurrences = 0u;
    u64 frame_index = 0u;
};

// Shared immutable procedural fallback texture (magenta/black checkerboard RGBA8).
[[nodiscard]] const ErrorTextureData& DefaultErrorTexture() noexcept;
[[nodiscard]] const ErrorSpriteMeta& DefaultErrorSpriteMeta() noexcept;
[[nodiscard]] const ErrorMeshMeta& DefaultErrorMeshMeta() noexcept;

// Owns throttled missing/corrupt asset warning state in fixed inline storage so
// steady-state render loops never heap-allocate when reporting failed loads.
class ErrorAssets {
public:
    using WarningCallback = std::move_only_function<void(const MissingAssetWarning&)>;

    explicit ErrorAssets(u32 throttle_window_frames = kDefaultWarningThrottleFrames) noexcept;

    void SetWarningCallback(WarningCallback callback);
    void SetThrottleWindowFrames(u32 frames) noexcept { m_throttle_frames = frames; }
    [[nodiscard]] u32 ThrottleWindowFrames() const noexcept { return m_throttle_frames; }

    void ResetWarnings() noexcept;

    // Returns true if the warning callback was emitted on this call, false if throttled.
    bool ReportMissingOrCorrupt(StrView asset_path, MissingAssetReason reason, u64 frame_index);

    [[nodiscard]] static std::span<const u8, kErrorTextureByteCount> TexturePixels() noexcept {
        return DefaultErrorTexture().rgba8;
    }
    [[nodiscard]] static const ErrorTextureData& Texture() noexcept { return DefaultErrorTexture(); }
    [[nodiscard]] static const ErrorSpriteMeta& SpriteMeta() noexcept { return DefaultErrorSpriteMeta(); }
    [[nodiscard]] static const ErrorMeshMeta& MeshMeta() noexcept { return DefaultErrorMeshMeta(); }

    [[nodiscard]] u64 EmittedCount() const noexcept { return m_emitted_count; }
    [[nodiscard]] u64 SuppressedCount() const noexcept { return m_suppressed_count; }

private:
    struct ThrottleEntry {
        StrID path_id{};
        u64 last_emitted_frame = 0u;
        u64 occurrences = 0u;
        bool occupied = false;
        bool emitted = false;
    };

    [[nodiscard]] ThrottleEntry& AcquireEntry(StrID path_id) noexcept;

    std::array<ThrottleEntry, kMaxTrackedWarningPaths> m_entries{};
    WarningCallback m_callback;
    u32 m_throttle_frames = kDefaultWarningThrottleFrames;
    u64 m_emitted_count = 0u;
    u64 m_suppressed_count = 0u;
};

} // namespace client
