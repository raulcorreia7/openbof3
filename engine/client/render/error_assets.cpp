#include <engine/client/error_assets.hpp>

namespace client {

namespace {

inline constexpr usize kAlphaChannelOffset = 3u;
inline constexpr std::array<u16, kErrorMeshIndexCount> kErrorCubeIndices = {
    0u, 2u, 1u, 0u, 3u, 2u, // back
    4u, 5u, 6u, 4u, 6u, 7u, // front
    0u, 4u, 7u, 0u, 7u, 3u, // left
    1u, 2u, 6u, 1u, 6u, 5u, // right
    3u, 7u, 6u, 3u, 6u, 2u, // top
    0u, 1u, 5u, 0u, 5u, 4u, // bottom
};

[[nodiscard]] constexpr ErrorTextureData BuildErrorTexture() noexcept {
    ErrorTextureData tex{};
    for (u32 y = 0u; y < kErrorTextureSizePx; ++y) {
        const u32 cell_y = y / kErrorCheckerCellPx;
        for (u32 x = 0u; x < kErrorTextureSizePx; ++x) {
            const u32 cell_x = x / kErrorCheckerCellPx;
            const bool magenta = ((cell_x + cell_y) & 1u) == 0u;
            const usize offset = (static_cast<usize>(y) * kErrorTextureSizePx + x) * kErrorTextureChannels;
            tex.rgba8[offset + 0u] = magenta ? kErrorMagentaR : kErrorBlackR;
            tex.rgba8[offset + 1u] = magenta ? kErrorMagentaG : kErrorBlackG;
            tex.rgba8[offset + 2u] = magenta ? kErrorMagentaB : kErrorBlackB;
            tex.rgba8[offset + kAlphaChannelOffset] = kErrorOpaqueA;
        }
    }
    return tex;
}

[[nodiscard]] constexpr ErrorMeshMeta BuildErrorMesh() noexcept {
    constexpr f32 kH = kErrorMeshHalfExtentM;
    ErrorMeshMeta mesh{};
    mesh.vertices = {{
        {-kH, -kH, -kH, 0.0f, 0.0f},
        {kH, -kH, -kH, 1.0f, 0.0f},
        {kH, kH, -kH, 1.0f, 1.0f},
        {-kH, kH, -kH, 0.0f, 1.0f},
        {-kH, -kH, kH, 0.0f, 0.0f},
        {kH, -kH, kH, 1.0f, 0.0f},
        {kH, kH, kH, 1.0f, 1.0f},
        {-kH, kH, kH, 0.0f, 1.0f},
    }};
    mesh.indices = kErrorCubeIndices;
    return mesh;
}

inline constexpr ErrorTextureData kDefaultTexture = BuildErrorTexture();
inline constexpr ErrorSpriteMeta kDefaultSprite{};
inline constexpr ErrorMeshMeta kDefaultMesh = BuildErrorMesh();

} // namespace

StrView MissingAssetReasonName(MissingAssetReason reason) noexcept {
    switch (reason) {
    case MissingAssetReason::Missing:
        return "missing";
    case MissingAssetReason::Corrupt:
        return "corrupt";
    case MissingAssetReason::UnsupportedFormat:
        return "unsupported_format";
    case MissingAssetReason::DecodeFailed:
        return "decode_failed";
    }
    return "unknown";
}

const ErrorTextureData& DefaultErrorTexture() noexcept {
    return kDefaultTexture;
}

const ErrorSpriteMeta& DefaultErrorSpriteMeta() noexcept {
    return kDefaultSprite;
}

const ErrorMeshMeta& DefaultErrorMeshMeta() noexcept {
    return kDefaultMesh;
}

ErrorAssets::ErrorAssets(u32 throttle_window_frames) noexcept : m_throttle_frames(throttle_window_frames) {}

void ErrorAssets::SetWarningCallback(WarningCallback callback) {
    m_callback = std::move(callback);
}

void ErrorAssets::ResetWarnings() noexcept {
    m_entries = {};
    m_emitted_count = 0u;
    m_suppressed_count = 0u;
}

ErrorAssets::ThrottleEntry& ErrorAssets::AcquireEntry(StrID path_id) noexcept {
    usize free_index = kMaxTrackedWarningPaths;
    usize oldest_index = 0u;
    u64 oldest_frame = m_entries[0].last_emitted_frame;
    for (usize i = 0u; i < kMaxTrackedWarningPaths; ++i) {
        if (m_entries[i].occupied && m_entries[i].path_id == path_id) {
            return m_entries[i];
        }
        if (!m_entries[i].occupied && free_index == kMaxTrackedWarningPaths) {
            free_index = i;
        }
        if (m_entries[i].occupied && m_entries[i].last_emitted_frame < oldest_frame) {
            oldest_frame = m_entries[i].last_emitted_frame;
            oldest_index = i;
        }
    }
    const usize slot = free_index < kMaxTrackedWarningPaths ? free_index : oldest_index;
    m_entries[slot] = ThrottleEntry{path_id, 0u, 0u, true, false};
    return m_entries[slot];
}

bool ErrorAssets::ReportMissingOrCorrupt(StrView asset_path, MissingAssetReason reason, u64 frame_index) {
    const StrID path_id{asset_path};
    ThrottleEntry& entry = AcquireEntry(path_id);
    ++entry.occurrences;

    const bool window_elapsed =
        !entry.emitted || m_throttle_frames == 0u ||
        (frame_index >= entry.last_emitted_frame && (frame_index - entry.last_emitted_frame) >= m_throttle_frames);
    if (!window_elapsed) {
        ++m_suppressed_count;
        return false;
    }

    entry.emitted = true;
    entry.last_emitted_frame = frame_index;
    ++m_emitted_count;
    if (m_callback) {
        m_callback(MissingAssetWarning{asset_path, reason, entry.occurrences, frame_index});
    }
    return true;
}

} // namespace client
