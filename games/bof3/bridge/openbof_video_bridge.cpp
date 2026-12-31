#include "openbof_video_bridge.hpp"

#include <engine/core/hash.hpp>

#include "compat/compat_platform.hpp"
#include "gpu/precision.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

constexpr i32 kVramW = static_cast<i32>(psx::kCanonicalVRAMWidth);
constexpr i32 kVramH = static_cast<i32>(psx::kCanonicalVRAMHeight);
constexpr i32 kVramXMask = kVramW - 1;
constexpr i32 kVramYMask = kVramH - 1;
constexpr i32 kPageDim = 256;
constexpr f32 kInvPageDim = 1.0f / 256.0f;
constexpr usize kPageRgbaBytes = static_cast<usize>(kPageDim) * static_cast<usize>(kPageDim) * 4u;

constexpr u64 kWhiteTextureId = 0x5053580000000001ULL;
constexpr u64 kDisplayVramTextureId = 0x5053580000000002ULL;
constexpr u64 kMovieTextureId = 0x5053580000000003ULL;
constexpr u64 kPsxTexIdBase = 0x5053580000001000ULL;

constexpr u64 kDynamicMeshDrawIdTag = 1ULL << 61u;
constexpr u64 kDrawIdPayloadMask = (1ULL << 60u) - 1ULL;

constexpr u32 kCoordBits = 11u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kHalfMask = 0xFFFFu;
constexpr u32 kByteShift = 8u;
constexpr u32 kHalfShift = 16u;
constexpr u32 kOpcodeShift = 24u;

constexpr f32 kStandard4x3Aspect = 4.0f / 3.0f;
constexpr f32 kWidescreenDeadzone = 1.025f;
constexpr f32 kCameraDistance = 1.0f;
constexpr f32 kCameraFocal = 2.0f;
constexpr f32 kCameraNear = 0.05f;
constexpr f32 kCameraFar = 100.0f;
constexpr f32 kMaxVertPlusVfovRad = 2.0f * std::numbers::pi_v<f32> / 3.0f;

constexpr f32 kMinDepthNdc = 0.05f;
constexpr f32 kMaxDepthNdc = 0.95f;
constexpr f32 kPsxNearZ = 512.0f;
constexpr f32 kPsxFarZ = 16384.0f;
constexpr f32 kEmissiveLift = 1.22f;
constexpr f32 kEmissiveLiftCap = 1.45f;

constexpr u32 kLayerBackdrop = 1u;
constexpr u32 kLayerFieldScene = 2u;
constexpr u32 kLayerSceneBack = 3u;
constexpr u32 kLayerBattleScene = 4u;
constexpr u32 kLayerEffect = 5u;
constexpr u32 kLayerEffectFront = 6u;
constexpr u32 kLayerInactive = 10u;
constexpr u32 kLayerGameUi = 11u;
constexpr u32 kLayerTopFade = 15u;

constexpr u8 kDrawMetaFlagWidescreenStaged = contract::kDrawMetaFlagWidescreenStaged;

constexpr psx::GPURegisters kResetGpuRegisters{
    .disp_w = psx::kRetailViewportWidth,
    .disp_h = psx::GPURegisters::kDefaultHeight,
    .area_end_x = psx::kRetailViewportWidth - 1,
    .area_end_y = psx::GPURegisters::kDefaultHeight - 1,
};

[[nodiscard]] constexpr u8 Expand5To8(u16 c5) noexcept {
    return static_cast<u8>((c5 << 3u) | (c5 >> 2u));
}

[[nodiscard]] constexpr u16 PackRgb555(u8 r, u8 g, u8 b) noexcept {
    return static_cast<u16>((static_cast<u16>(r >> 3u)) | (static_cast<u16>(g >> 3u) << 5u) |
                            (static_cast<u16>(b >> 3u) << 10u));
}

[[nodiscard]] constexpr bool RectFitsVram(const psx::VideoRect& r) noexcept {
    return r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= kVramW && r.y + r.h <= kVramH;
}

[[nodiscard]] constexpr u8 MapAbrToBlend(u32 abr) noexcept {
    switch (abr & 3u) {
    case 0u:
        return sdk::kBlendAlpha;
    case 1u:
        return sdk::kBlendAdditive;
    case 2u:
        return sdk::kBlendSubtractive;
    default:
        return sdk::kBlendQuarterAdditive;
    }
}

[[nodiscard]] constexpr f32 SemiVertexAlpha(u32 abr) noexcept {
    return (abr & 3u) == 0u ? 0.5f : 1.0f;
}

[[nodiscard]] constexpr u32 LayerForPrimitive(psx::DrawBucket bucket, psx::SceneLayer scene_layer) noexcept {
    switch (bucket) {
    case psx::DrawBucket::Backdrop:
        return kLayerBackdrop;
    case psx::DrawBucket::FieldScene:
        return kLayerFieldScene;
    case psx::DrawBucket::SceneBack:
        return kLayerSceneBack;
    case psx::DrawBucket::BattleScene:
        return kLayerBattleScene;
    case psx::DrawBucket::Effect:
        return kLayerEffect;
    case psx::DrawBucket::EffectFront:
        return kLayerEffectFront;
    case psx::DrawBucket::GameUI:
        return kLayerGameUi;
    case psx::DrawBucket::TopFade:
        return kLayerTopFade;
    case psx::DrawBucket::Unknown:
        break;
    }
    if (scene_layer == psx::SceneLayer::Overlay) return kLayerGameUi;
    if (scene_layer == psx::SceneLayer::World) return kLayerSceneBack;
    return kLayerInactive;
}

[[nodiscard]] constexpr bool IsUiLayer(u32 layer) noexcept {
    return layer >= kLayerInactive;
}

[[nodiscard]] constexpr u32 PackHiddenSlots(psx::HiddenSlots hs) noexcept {
    return static_cast<u32>(hs.first) | (static_cast<u32>(hs.last) << 8u) | (static_cast<u32>(hs.second_first) << 16u) |
           (static_cast<u32>(hs.second_last) << 24u);
}

[[nodiscard]] u64 MakeTextureKey(u16 tpage, u16 clut, u32 twin, u8 mask_mode, psx::HiddenSlots hidden_slots) noexcept {
    const u32 tx = tpage & 0x0Fu;
    const u32 ty = (tpage >> 4u) & 1u;
    const u32 raw_bpp = (tpage >> 7u) & 3u;
    const u32 bpp = raw_bpp >= 2u ? 2u : raw_bpp;
    const u32 eff_clut = bpp < 2u ? (static_cast<u32>(clut) & 0x7FFFu) : 0u;
    const u64 base = static_cast<u64>(tx) | (static_cast<u64>(ty) << 4u) | (static_cast<u64>(bpp) << 5u) |
                     (static_cast<u64>(mask_mode & 3u) << 7u) | (static_cast<u64>(eff_clut) << 9u) |
                     (static_cast<u64>(twin) << 25u);
    if (bpp < 2u && !hidden_slots.Empty()) {
        return ::core::Fnv1a64MixU64(base, static_cast<u64>(PackHiddenSlots(hidden_slots))) | (1ULL << 63u);
    }
    return base;
}

[[nodiscard]] constexpr bool SameScissor(const sdk::ScissorRect& a, const sdk::ScissorRect& b) noexcept {
    if (a.enabled != b.enabled) return false;
    if (!a.enabled) return true;
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

[[nodiscard]] constexpr bool SameMetaClass(const sdk::DrawMeta& a, const sdk::DrawMeta& b) noexcept {
    return a.render_class == b.render_class && a.flags == b.flags && a.reserved == b.reserved;
}

struct CameraFocals {
    f32 half_focal_x = 1.0f;
    f32 half_focal_y = 1.0f;
};

// Matches engine/client/render/display_layout.cpp ResolveSceneCameraFocals exactly.
[[nodiscard]] CameraFocals ComputeCameraHalfFocals(f32 focal, f32 render_aspect) noexcept {
    const f32 aspect = (std::isfinite(render_aspect) && render_aspect > 0.0f) ? render_aspect : kStandard4x3Aspect;
    if (aspect >= kStandard4x3Aspect) {
        return {0.5f * (focal / aspect), 0.5f * focal};
    }
    const f32 min_focal_y = 1.0f / std::tan(0.5f * kMaxVertPlusVfovRad);
    const f32 focal_x = focal / kStandard4x3Aspect;
    const f32 focal_y = std::max(focal_x * aspect, min_focal_y);
    return {0.5f * (focal_y / aspect), 0.5f * focal_y};
}

// Inverts renderer_world_scene.cpp ProjectCameraSpacePoint so vertices project to exact (sx, sy, depth_ndc).
[[nodiscard]] sdk::Float3 UnprojectScreenToWorld(f32 sx, f32 sy, f32 depth_ndc, const CameraFocals& focals) noexcept {
    const f32 d = std::clamp(depth_ndc, kMinDepthNdc, kMaxDepthNdc);
    const f32 span_ratio = (kCameraFar - kCameraNear) / kCameraFar;
    const f32 denom = std::max(1e-4f, 1.0f - (d * span_ratio));
    const f32 cam_z = std::clamp(kCameraNear / denom, kCameraNear + 1e-3f, kCameraFar - 1.0f);
    const f32 wx = (sx - 0.5f) * cam_z / std::max(1e-5f, focals.half_focal_x);
    const f32 wy = (0.5f - sy) * cam_z / std::max(1e-5f, focals.half_focal_y);
    const f32 wz = kCameraDistance - cam_z;
    return {wx, wy, wz};
}

[[nodiscard]] f32 MapViewZToDepthNdc(f32 view_z, f32 fallback_ndc) noexcept {
    if (!(view_z > 0.0f) || !std::isfinite(view_z)) return fallback_ndc;
    const f32 clamped = std::clamp(view_z, kPsxNearZ, kPsxFarZ);
    const f32 t = (1.0f - (kPsxNearZ / clamped)) / (1.0f - (kPsxNearZ / kPsxFarZ));
    return std::clamp(kMinDepthNdc + t * (kMaxDepthNdc - kMinDepthNdc), kMinDepthNdc, kMaxDepthNdc);
}

[[nodiscard]] bool UnwrapMirroredQuadAxis(std::array<f32, 4u>& uvs, usize n_verts) noexcept {
    if (n_verts != 4u) return false;
    f32 lo = uvs[0];
    f32 hi = uvs[0];
    for (usize i = 1u; i < n_verts; ++i) {
        lo = std::min(lo, uvs[i]);
        hi = std::max(hi, uvs[i]);
    }
    // Mirrored sprite cells (width <= 32) encode exclusive -1 as 255.
    if (hi == 255.0f && lo < 32.0f) {
        for (usize i = 0u; i < n_verts; ++i) {
            uvs[i] = (uvs[i] == 255.0f) ? 0.0f : (uvs[i] + 1.0f);
        }
        return true;
    }
    return false;
}

[[nodiscard]] sdk::ColorRGBA ElementLightColor(u16 element_mask) noexcept {
    // Elemental tint heuristic for active battle spells.
    if ((element_mask & 0x01u) != 0u) return {1.0f, 0.45f, 0.15f, 1.0f};  // Fire
    if ((element_mask & 0x02u) != 0u) return {0.35f, 0.78f, 1.0f, 1.0f};  // Ice / Water
    if ((element_mask & 0x04u) != 0u) return {1.0f, 0.90f, 0.30f, 1.0f};  // Thunder
    if ((element_mask & 0x08u) != 0u) return {0.42f, 0.95f, 0.55f, 1.0f}; // Wind
    if ((element_mask & 0x10u) != 0u) return {0.82f, 0.65f, 0.35f, 1.0f}; // Earth
    if ((element_mask & 0x20u) != 0u) return {0.95f, 0.95f, 1.0f, 1.0f};  // Holy
    return {0.75f, 0.55f, 1.0f, 1.0f};                                    // Arcane / default
}

[[nodiscard]] sdk::CameraView MakeScreenCamera(u64 cut_epoch, bool allow_widescreen) noexcept {
    sdk::CameraView cam{};
    cam.rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    cam.distance = kCameraDistance;
    cam.focal_length = kCameraFocal;
    cam.near_plane = kCameraNear;
    cam.far_plane = kCameraFar;
    cam.cut_epoch = cut_epoch;
    cam.allow_widescreen = allow_widescreen;
    return cam;
}

[[nodiscard]] sdk::SceneEnvironment MakeNeutralEnv(sdk::ColorRGBA clear = {0.0f, 0.0f, 0.0f, 1.0f}) noexcept {
    sdk::SceneEnvironment env{};
    env.clear_color = clear;
    env.ambient_color = {1.0f, 1.0f, 1.0f, 1.0f};
    env.sun_color = {1.0f, 1.0f, 1.0f, 1.0f};
    env.sun_direction = {0.0f, -1.0f, 0.0f};
    env.tonemap = sdk::kTonemapOriginal;
    env.interior = true;
    env.hd_lighting = false;
    return env;
}

[[nodiscard]] sdk::SpriteDraw MakeScreenQuadSprite(f32 x, f32 w, u64 tex_id, u32 layer) noexcept {
    sdk::SpriteDraw sp{};
    sp.position = {x, 0.0f, 0.0f};
    sp.size = {w, 1.0f};
    sp.uv_max = {1.0f, 1.0f};
    sp.color = {1.0f, 1.0f, 1.0f, 1.0f};
    sp.texture_id = tex_id;
    sp.layer = layer;
    sp.blend = sdk::kBlendAlpha;
    return sp;
}

} // namespace

VideoBridge::VideoBridge() {
    m_gpu = kResetGpuRegisters;
    m_page_gen.fill(1u);
    m_clut_slot_gen.fill(1u);
    m_tex_decode_scratch.resize(kPageRgbaBytes, 0u);
    m_display_rgba_scratch.reserve(static_cast<usize>(640u) * 480u * 4u);
    m_tex_by_key.reserve(kMaxTextureCacheSlots * 2u);

    for (auto& page : m_pages) {
        page.vertices.reserve(16384u);
        page.prims.reserve(4096u);
    }
    m_pages[0].origin_y = 0;
    m_pages[1].origin_y = psx::GPURegisters::kDefaultHeight;

    m_flush_vertices.reserve(32768u);
    m_flush_indices.reserve(49152u);
    m_flush_slices.reserve(1024u);
    m_flush_meshes.reserve(1024u);
    m_flush_meta.reserve(1024u);
    m_flush_sprites.reserve(16u);
    m_flush_lights.reserve(16u);
    m_flush_casters.reserve(16u);
}

void VideoBridge::Reset() {
    m_gpu = kResetGpuRegisters;
    m_scene_layer = psx::SceneLayer::Inactive;
    m_draw_bucket = psx::DrawBucket::Unknown;
    m_viewport_clip = false;
    for (auto& page : m_pages) {
        page.vertices.clear();
        page.prims.clear();
        page.has_field_env = false;
        page.has_direct_vram_bg = false;
        page.started_this_frame = false;
        page.dirty_since_present = false;
        page.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    }
    m_last_drawn_page = 0;
}

void VideoBridge::HardReset() {
    Reset();
    m_vram.fill(0u);
    ++m_vram_gen;
    m_page_gen.fill(m_vram_gen);
    m_clut_slot_gen.fill(m_vram_gen);
    m_tex_by_key.clear();
    for (auto& slot : m_tex_slots) {
        slot = {};
    }
    m_white_uploaded = false;
    m_last_vram_bg_gen = 0u;
    m_last_vram_bg_key = 0u;
    m_movie_frame = {};
    ++m_camera_cut_epoch;
    ++m_warp_epoch;
}

void VideoBridge::DisplayEnable(bool on) {
    m_gpu.disp_on = on;
}

void VideoBridge::DisplayArea(u32 x, u32 y) {
    m_gpu.disp_x = static_cast<i32>(x);
    m_gpu.disp_y = static_cast<i32>(y);
}

void VideoBridge::DisplayHorizontalRange(u32 start, u32 end) {
    m_gpu.SetHorizontalRange(start, end);
}

void VideoBridge::DisplayVerticalRange(u32 /*start*/, u32 /*end*/) {}

void VideoBridge::SetDisplayMode(const psx::VideoDisplayMode& mode) {
    m_gpu.SetDisplayMode(mode);
}

void VideoBridge::SetTexpageMode(const psx::VideoTexpageMode& mode) {
    m_gpu.SetTexpageMode(mode);
}

void VideoBridge::SetTextureWindow(u32 mask_x, u32 mask_y, u32 off_x, u32 off_y) {
    m_gpu.SetTextureWindow(mask_x, mask_y, off_x, off_y);
}

void VideoBridge::SetSceneLayer(psx::SceneLayer layer, FieldEnvironment environment) {
    m_scene_layer = layer;
    if (layer == psx::SceneLayer::World) {
        m_current_field_env = environment;
        m_last_field_env = environment;
        if (!IsOffscreenDrawTarget()) {
            const i32 page_idx = ActiveDrawPageIndex();
            auto& page = m_pages[static_cast<usize>(page_idx)];
            page.field_env = environment;
            page.has_field_env = true;
            page.has_direct_vram_bg = false;
        }
    }
}

void VideoBridge::SetDrawBucket(psx::DrawBucket bucket) {
    m_draw_bucket = bucket;
}

void VideoBridge::CaptureScene(std::vector<u8>& out) {
    out.resize(sizeof(FieldEnvironment));
    std::memcpy(out.data(), &m_last_field_env, sizeof(FieldEnvironment));
}

void VideoBridge::RestoreScene(std::span<const u8> in) {
    if (in.size() == sizeof(FieldEnvironment)) {
        std::memcpy(&m_last_field_env, in.data(), sizeof(FieldEnvironment));
        m_current_field_env = m_last_field_env;
    }
}

void VideoBridge::SetViewportClip(bool enabled) {
    m_viewport_clip = enabled;
}

void VideoBridge::SetAreaStart(i32 x, i32 y) {
    m_gpu.area_start_x = x;
    m_gpu.area_start_y = y;
}

void VideoBridge::SetAreaEnd(i32 x, i32 y) {
    m_gpu.area_end_x = x;
    m_gpu.area_end_y = y;
}

void VideoBridge::SetOffset(i32 x, i32 y) {
    m_gpu.draw_offset_x = psx::compat::SignExtend<kCoordBits>(static_cast<u32>(x));
    m_gpu.draw_offset_y = psx::compat::SignExtend<kCoordBits>(static_cast<u32>(y));
}

void VideoBridge::SetMask(i32 set_mask, i32 check_mask) {
    m_gpu.set_mask = set_mask != 0;
    m_gpu.check_mask = check_mask != 0;
}

void VideoBridge::MarkVramRectDirty(i32 x, i32 y, i32 w, i32 h) noexcept {
    if (w <= 0 || h <= 0) return;
    const i32 cw = std::min(w, kVramW);
    const i32 ch = std::min(h, kVramH);
    const u64 gen = ++m_vram_gen;

    const u32 sx0 = static_cast<u32>(x) & static_cast<u32>(kVramXMask);
    const u32 sy0 = static_cast<u32>(y) & static_cast<u32>(kVramYMask);

    // Mark touched 64x256 texture page slots (max 16 cols x 2 rows).
    const u32 first_px = sx0 >> 6u;
    const u32 last_px = (sx0 + static_cast<u32>(cw - 1)) >> 6u;
    const u32 first_py = sy0 >> 8u;
    const u32 last_py = (sy0 + static_cast<u32>(ch - 1)) >> 8u;
    for (u32 py = first_py; py <= last_py; ++py) {
        const u32 row_slot = (py & 1u) * 16u;
        for (u32 px = first_px; px <= last_px; ++px) {
            m_page_gen[row_slot + (px & 15u)] = gen;
        }
    }

    // Mark touched 16-halfword CLUT slots on every affected row.
    const u32 first_cx = sx0 >> 4u;
    const u32 last_cx = (sx0 + static_cast<u32>(cw - 1)) >> 4u;
    for (i32 row = 0; row < ch; ++row) {
        const u32 vy = (sy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const usize row_base = static_cast<usize>(vy) * kClutRowSlots;
        for (u32 cx = first_cx; cx <= last_cx; ++cx) {
            m_clut_slot_gen[row_base + (cx & 63u)] = gen;
        }
    }
}

u64 VideoBridge::ComputePageGen(u32 tx, u32 ty, u32 bpp) const noexcept {
    const u32 cols = (bpp == 0u) ? 1u : (bpp == 1u ? 2u : 4u);
    const u32 row_base = (ty & 1u) * 16u;
    u64 max_gen = 0u;
    for (u32 i = 0u; i < cols; ++i) {
        max_gen = std::max(max_gen, m_page_gen[row_base + ((tx + i) & 15u)]);
    }
    return max_gen;
}

u64 VideoBridge::ComputeClutGen(u32 bpp, u16 clut) const noexcept {
    if (bpp >= 2u) return 0u;
    const u32 clut_x_slot = static_cast<u32>(clut) & 0x3Fu;
    const u32 clut_y = (static_cast<u32>(clut) >> 6u) & 0x1FFu;
    const usize row_base = static_cast<usize>(clut_y) * kClutRowSlots;
    if (bpp == 0u) {
        return m_clut_slot_gen[row_base + clut_x_slot];
    }
    u64 max_gen = 0u;
    for (u32 i = 0u; i < 16u; ++i) {
        max_gen = std::max(max_gen, m_clut_slot_gen[row_base + ((clut_x_slot + i) & 63u)]);
    }
    return max_gen;
}

i32 VideoBridge::ActiveDrawPageIndex() const noexcept {
    if (m_gpu.disp_h > psx::GPURegisters::kDefaultHeight) return 0;
    return m_gpu.area_start_y >= psx::GPURegisters::kDefaultHeight ? 1 : 0;
}

bool VideoBridge::IsOffscreenDrawTarget() const noexcept {
    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    if (m_gpu.area_start_x >= base_w) return true;
    if (m_gpu.area_start_y >= 2 * psx::GPURegisters::kDefaultHeight) return true;
    if (m_gpu.area_end_x < m_gpu.area_start_x || m_gpu.area_end_y < m_gpu.area_start_y) return true;
    return false;
}

void VideoBridge::PreparePageForDraw(i32 page_idx) noexcept {
    auto& page = m_pages[static_cast<usize>(page_idx)];
    if (!page.started_this_frame) {
        page.vertices.clear();
        page.prims.clear();
        page.has_field_env = false;
        page.started_this_frame = true;
        page.origin_y = (m_gpu.disp_h <= psx::GPURegisters::kDefaultHeight && page_idx == 1)
                            ? psx::GPURegisters::kDefaultHeight
                            : 0;
    }
    page.dirty_since_present = true;
    m_last_drawn_page = page_idx;
}

void VideoBridge::ClearImage(const psx::VideoRect& rect, u8 r, u8 g, u8 b) {
    const i32 w = std::clamp<i32>(rect.w, 0, kVramW);
    const i32 h = std::clamp<i32>(rect.h, 0, kVramH);
    if (w <= 0 || h <= 0) return;

    const u16 color = PackRgb555(r, g, b);
    const u32 ox = static_cast<u32>(rect.x) & static_cast<u32>(kVramXMask);
    const u32 oy = static_cast<u32>(rect.y) & static_cast<u32>(kVramYMask);
    for (i32 row = 0; row < h; ++row) {
        const usize vy = (oy + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        u16* dst_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
        if (ox + static_cast<u32>(w) <= psx::kCanonicalVRAMWidth) {
            std::fill_n(dst_row + ox, static_cast<usize>(w), color);
        } else {
            for (i32 col = 0; col < w; ++col) {
                dst_row[(ox + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)] = color;
            }
        }
    }
    MarkVramRectDirty(rect.x, rect.y, w, h);

    // Check if this ClearImage targets a full display page (0 or 1).
    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (rect.x <= 0 && rect.x + w >= base_w && h >= base_h) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && rect.y >= base_h) ? 1 : 0;
        auto& page = m_pages[static_cast<usize>(page_idx)];
        page.vertices.clear();
        page.prims.clear();
        page.has_field_env = false;
        page.has_direct_vram_bg = false;
        page.started_this_frame = true;
        page.dirty_since_present = true;
        page.origin_y = page_idx == 1 ? psx::GPURegisters::kDefaultHeight : 0;
        page.clear_color = {static_cast<f32>(r) / 255.0f, static_cast<f32>(g) / 255.0f, static_cast<f32>(b) / 255.0f,
                            1.0f};
        m_last_drawn_page = page_idx;
    }
}

void VideoBridge::LoadImage(const psx::VideoRect& rect, const u32* pixels) {
    if (!RectFitsVram(rect)) return;
    const u16* src = psx::ResolveLoadImagePointer(pixels);
    if (src == nullptr) return;

    const auto* bytes = reinterpret_cast<const u8*>(src);
    const usize row_bytes = static_cast<usize>(rect.w) * sizeof(u16);
    for (i32 row = 0; row < rect.h; ++row) {
        const usize vy = static_cast<usize>(rect.y + row);
        u16* dst = m_vram.data() + (vy * psx::kCanonicalVRAMWidth) + static_cast<usize>(rect.x);
        std::memcpy(dst, bytes + (static_cast<usize>(row) * row_bytes), row_bytes);
    }
    MarkVramRectDirty(rect.x, rect.y, rect.w, rect.h);

    // Track direct 15-bit VRAM uploads into a display page (boot/title splash screens).
    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (!m_gpu.display_rgb24 && rect.x < base_w && rect.y < 2 * psx::GPURegisters::kDefaultHeight) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && rect.y >= base_h) ? 1 : 0;
        auto& page = m_pages[static_cast<usize>(page_idx)];
        page.has_direct_vram_bg = true;
        page.dirty_since_present = true;
        m_last_drawn_page = page_idx;
    }
}

void VideoBridge::StoreImage(const psx::VideoRect& rect, u32* pixels) {
    if (pixels == nullptr || !RectFitsVram(rect)) return;
    auto* bytes = reinterpret_cast<u8*>(pixels);
    const usize row_bytes = static_cast<usize>(rect.w) * sizeof(u16);
    for (i32 row = 0; row < rect.h; ++row) {
        const usize vy = static_cast<usize>(rect.y + row);
        const u16* src = m_vram.data() + (vy * psx::kCanonicalVRAMWidth) + static_cast<usize>(rect.x);
        std::memcpy(bytes + (static_cast<usize>(row) * row_bytes), src, row_bytes);
    }
}

void VideoBridge::MoveImage(const psx::VideoRect& rect, u32 dst_x, u32 dst_y) {
    if (rect.w <= 0 || rect.h <= 0) return;
    const i32 w = std::min<i32>(rect.w, kVramW);
    const i32 h = std::min<i32>(rect.h, kVramH);
    const u32 sx0 = static_cast<u32>(rect.x) & static_cast<u32>(kVramXMask);
    const u32 sy0 = static_cast<u32>(rect.y) & static_cast<u32>(kVramYMask);
    const u32 dx0 = static_cast<u32>(dst_x) & static_cast<u32>(kVramXMask);
    const u32 dy0 = static_cast<u32>(dst_y) & static_cast<u32>(kVramYMask);

    std::array<u16, psx::kCanonicalVRAMWidth> row_buf{};
    for (i32 row = 0; row < h; ++row) {
        const usize sy = (sy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const usize dy = (dy0 + static_cast<u32>(row)) & static_cast<u32>(kVramYMask);
        const u16* src_row = m_vram.data() + (sy * psx::kCanonicalVRAMWidth);
        u16* dst_row = m_vram.data() + (dy * psx::kCanonicalVRAMWidth);
        for (i32 col = 0; col < w; ++col) {
            row_buf[static_cast<usize>(col)] = src_row[(sx0 + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)];
        }
        for (i32 col = 0; col < w; ++col) {
            dst_row[(dx0 + static_cast<u32>(col)) & static_cast<u32>(kVramXMask)] = row_buf[static_cast<usize>(col)];
        }
    }
    MarkVramRectDirty(static_cast<i32>(dx0), static_cast<i32>(dy0), w, h);

    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (!m_gpu.display_rgb24 && static_cast<i32>(dx0) < base_w &&
        static_cast<i32>(dy0) < 2 * psx::GPURegisters::kDefaultHeight) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && static_cast<i32>(dy0) >= base_h) ? 1 : 0;
        m_pages[static_cast<usize>(page_idx)].has_direct_vram_bg = true;
        m_pages[static_cast<usize>(page_idx)].dirty_since_present = true;
    }
}

i32 VideoBridge::DecodePolygon(const u32* packets, i32 max_len, u8 code) {
    const bool textured = (code & 0x04u) != 0u;
    const bool quad = (code & 0x08u) != 0u;
    const bool gouraud = (code & 0x10u) != 0u;
    const bool semi = (code & 0x02u) != 0u;
    const bool raw_tex = textured && ((code & 0x01u) != 0u);
    const usize n_verts = quad ? 4u : 3u;

    std::array<i16, 4u> raw_x{};
    std::array<i16, 4u> raw_y{};
    std::array<f32, 4u> u_arr{};
    std::array<f32, 4u> v_arr{};
    std::array<u32, 4u> col_arr{};
    std::array<const void*, 4u> xy_addrs{};

    u16 clut = 0u;
    u16 tpage = m_gpu.cur_tpage;
    u32 color_word = packets[0];
    i32 at = 1;

    for (usize i = 0u; i < n_verts && at < max_len; ++i) {
        col_arr[i] = color_word;
        xy_addrs[i] = &packets[at];
        const u32 xy = packets[at++];
        raw_x[i] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy));
        raw_y[i] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift));
        if (textured && at < max_len) {
            const u32 uv = packets[at++];
            u_arr[i] = static_cast<f32>(uv & kByteMask);
            v_arr[i] = static_cast<f32>((uv >> kByteShift) & kByteMask);
            if (i == 0u) clut = static_cast<u16>(uv >> kHalfShift);
            if (i == 1u) {
                tpage = static_cast<u16>(uv >> kHalfShift);
                // PS1 hardware updates texpage low 9 bits from textured polygon packets.
                m_gpu.cur_tpage = static_cast<u16>((m_gpu.cur_tpage & ~0x01FFu) | (tpage & 0x01FFu));
            }
        }
        if (gouraud && i + 1u < n_verts && at < max_len) {
            color_word = packets[at++];
        }
    }

    if (IsOffscreenDrawTarget()) return at;

    // PS1 hardware discards polygons whose span exceeds 1024x512 (expanded by widescreen cols).
    const i32 max_span_x = kVramW + (2 * psx::WidescreenHostExtraCols());
    i32 min_x = raw_x[0];
    i32 max_x = raw_x[0];
    i32 min_y = raw_y[0];
    i32 max_y = raw_y[0];
    for (usize i = 1u; i < n_verts; ++i) {
        min_x = std::min<i32>(min_x, raw_x[i]);
        max_x = std::max<i32>(max_x, raw_x[i]);
        min_y = std::min<i32>(min_y, raw_y[i]);
        max_y = std::max<i32>(max_y, raw_y[i]);
    }
    if ((max_x - min_x) >= max_span_x || (max_y - min_y) >= kVramH) {
        return at;
    }

    if (textured && m_gpu.cur_twin == psx::GPURegisters::kDefaultWindow) {
        const bool unwrapped_u = UnwrapMirroredQuadAxis(u_arr, n_verts);
        const bool unwrapped_v = UnwrapMirroredQuadAxis(v_arr, n_verts);
        if (n_verts == 4u && raw_x[0] == raw_x[2] && raw_x[1] == raw_x[3] && raw_y[0] == raw_y[1] &&
            raw_y[2] == raw_y[3] && u_arr[0] == u_arr[2] && u_arr[1] == u_arr[3] && v_arr[0] == v_arr[1] &&
            v_arr[2] == v_arr[3]) {
            const i32 dx = static_cast<i32>(raw_x[1]) - static_cast<i32>(raw_x[0]);
            const i32 dy = static_cast<i32>(raw_y[2]) - static_cast<i32>(raw_y[0]);
            if (dx != 0 && dy != 0) {
                const f32 du = u_arr[1] - u_arr[0];
                const f32 dv = v_arr[2] - v_arr[0];
                if (!unwrapped_u && du != 0.0f && ((dx > 0) != (du > 0.0f))) {
                    for (f32& u : u_arr) u += 1.0f;
                }
                if (!unwrapped_v && dv != 0.0f && ((dy > 0) != (dv > 0.0f))) {
                    for (f32& v : v_arr) v += 1.0f;
                }
            }
        }
    }

    // Lookup precision float coordinates + GTE view_z and primitive owner metadata.
    const psx::PrimitiveOwner owner = psx::FindPrimitiveOwner(packets);
    psx::FieldProjection field_proj{};
    std::array<PreciseVertex, 4u> precise{};
    bool has_precise = false;
    if (const PreciseVertex* corners = psx::FindProjection(packets, &field_proj); corners != nullptr) {
        for (usize i = 0u; i < n_verts; ++i) precise[i] = corners[i];
        has_precise = true;
    } else if (psx::FindProjectedVertices(xy_addrs.data(), n_verts, precise.data())) {
        has_precise = true;
    }

    // Validate precise points match packed integer coordinates (guards against stale cache hits).
    if (has_precise) {
        constexpr f32 kTolerance = 2.0f;
        for (usize i = 0u; i < n_verts; ++i) {
            const u32 packed =
                static_cast<u16>(raw_x[i]) | (static_cast<u32>(static_cast<u16>(raw_y[i])) << kHalfShift);
            const auto& pt = precise[i];
            const bool ok = pt.packed == packed && pt.depth > 0.0f && std::isfinite(pt.x) && std::isfinite(pt.y) &&
                            std::isfinite(pt.depth) && std::fabs(pt.x - static_cast<f32>(raw_x[i])) < kTolerance &&
                            std::fabs(pt.y - static_cast<f32>(raw_y[i])) < kTolerance;
            if (!ok) {
                has_precise = false;
                break;
            }
        }
    }

    const i32 page_idx = ActiveDrawPageIndex();
    PreparePageForDraw(page_idx);
    auto& page = m_pages[static_cast<usize>(page_idx)];

    const bool use_subpixel = psx::PrecisionEnabled();
    const f32 off_x = static_cast<f32>(m_gpu.draw_offset_x + owner.offset.x);
    const f32 off_y = static_cast<f32>(m_gpu.draw_offset_y + owner.offset.y - page.origin_y);
    const f32 sub_x = (use_subpixel && owner.anchored) ? owner.sub_x : 0.0f;
    const f32 sub_y = (use_subpixel && owner.anchored) ? owner.sub_y : 0.0f;

    const u32 first_v = static_cast<u32>(page.vertices.size());
    for (usize i = 0u; i < n_verts; ++i) {
        RecordedVertex rv{};
        if (has_precise && use_subpixel) {
            rv.x = precise[i].x + off_x;
            rv.y = precise[i].y + off_y;
            rv.view_z = precise[i].depth;
        } else {
            rv.x = static_cast<f32>(raw_x[i]) + off_x + sub_x;
            rv.y = static_cast<f32>(raw_y[i]) + off_y + sub_y;
            rv.view_z = has_precise ? precise[i].depth : field_proj.sprite_depth;
        }
        rv.u = u_arr[i];
        rv.v = v_arr[i];
        if (raw_tex) {
            rv.r = rv.g = rv.b = 128u;
        } else {
            rv.r = static_cast<u8>(col_arr[i] & kByteMask);
            rv.g = static_cast<u8>((col_arr[i] >> kByteShift) & kByteMask);
            rv.b = static_cast<u8>((col_arr[i] >> kHalfShift) & kByteMask);
        }
        page.vertices.push_back(rv);
    }

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = static_cast<u8>(n_verts);
    prim.textured = textured;
    prim.semi = semi;
    prim.raw_tex = raw_tex;
    prim.tpage = tpage;
    prim.clut = clut;
    prim.twin = m_gpu.cur_twin;
    prim.clip_x0 = static_cast<i16>(m_gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(m_gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(m_gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(m_gpu.area_end_y - page.origin_y);
    prim.viewport_clip = m_viewport_clip;
    prim.is_scrolling_decal = field_proj.step != 0u;
    prim.bucket = m_draw_bucket;
    prim.scene_layer = m_scene_layer;
    prim.owner_name = owner.name;
    prim.support_y = owner.has_world_pos ? owner.world_y : 0.0f;
    prim.battle_role = owner.battle_role;
    prim.owner_anchored = owner.anchored;
    prim.owner_raised = owner.raised;
    prim.owner_sprite = owner.sprite.active || owner.pose != 0u;
    prim.painted_shadow = owner.painted_shadow;
    page.prims.push_back(prim);
    return at;
}

i32 VideoBridge::DecodeRect(const u32* packets, i32 max_len, u8 code) {
    const bool textured = (code & 0x04u) != 0u;
    const bool semi = (code & 0x02u) != 0u;
    const bool raw_tex = textured && ((code & 0x01u) != 0u);
    const u32 size_kind = (static_cast<u32>(code) >> 3u) & 3u;
    const u32 color_word = packets[0];

    i32 at = 1;
    if (at >= max_len) return at;
    const u32 xy = packets[at++];
    const i32 rx = psx::compat::SignExtend<kCoordBits>(xy);
    const i32 ry = psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift);

    i32 tu = 0;
    i32 tv = 0;
    u16 clut = 0u;
    if (textured && at < max_len) {
        const u32 uv = packets[at++];
        tu = static_cast<i32>(uv & kByteMask);
        tv = static_cast<i32>((uv >> kByteShift) & kByteMask);
        clut = static_cast<u16>(uv >> kHalfShift);
    }

    i32 w = 0;
    i32 h = 0;
    switch (size_kind) {
    case 0u:
        if (at < max_len) {
            const u32 wh = packets[at++];
            const u32 w_mask = psx::WidescreenHostExtraCols() > 0 ? 0x7FFu : 0x3FFu;
            w = static_cast<i32>(wh & w_mask);
            h = static_cast<i32>((wh >> kHalfShift) & 0x1FFu);
        }
        break;
    case 1u:
        w = 1;
        h = 1;
        break;
    case 2u:
        w = 8;
        h = 8;
        break;
    default:
        w = 16;
        h = 16;
        break;
    }

    if (w <= 0 || h <= 0) return at;

    // Mirror opaque single-pixel and offscreen solid rects into software VRAM for bit-exact readbacks.
    if (!textured && !semi) {
        const i32 vx0 = std::max(rx + m_gpu.draw_offset_x, m_gpu.area_start_x);
        const i32 vy0 = std::max(ry + m_gpu.draw_offset_y, m_gpu.area_start_y);
        const i32 vx1 = std::min(rx + m_gpu.draw_offset_x + w - 1, m_gpu.area_end_x);
        const i32 vy1 = std::min(ry + m_gpu.draw_offset_y + h - 1, m_gpu.area_end_y);
        if ((size_kind == 1u || IsOffscreenDrawTarget()) && vx0 <= vx1 && vy0 <= vy1 && vx0 >= 0 && vy0 >= 0 &&
            vx1 < kVramW && vy1 < kVramH) {
            const u16 px = PackRgb555(static_cast<u8>(color_word & kByteMask),
                                      static_cast<u8>((color_word >> kByteShift) & kByteMask),
                                      static_cast<u8>((color_word >> kHalfShift) & kByteMask));
            for (i32 py = vy0; py <= vy1; ++py) {
                std::fill_n(m_vram.data() + (static_cast<usize>(py) * psx::kCanonicalVRAMWidth) +
                                static_cast<usize>(vx0),
                            static_cast<usize>(vx1 - vx0 + 1), px);
            }
            MarkVramRectDirty(vx0, vy0, vx1 - vx0 + 1, vy1 - vy0 + 1);
        }
    }

    if (IsOffscreenDrawTarget()) return at;

    const psx::PrimitiveOwner owner = psx::FindPrimitiveOwner(packets);
    psx::FieldProjection field_proj{};
    (void)psx::FindProjection(packets, &field_proj);

    const i32 page_idx = ActiveDrawPageIndex();
    PreparePageForDraw(page_idx);
    auto& page = m_pages[static_cast<usize>(page_idx)];

    const bool use_subpixel = psx::PrecisionEnabled();
    const f32 x0 = static_cast<f32>(rx + m_gpu.draw_offset_x + owner.offset.x) +
                   ((use_subpixel && owner.anchored) ? owner.sub_x : 0.0f);
    const f32 y0 = static_cast<f32>(ry + m_gpu.draw_offset_y + owner.offset.y - page.origin_y) +
                   ((use_subpixel && owner.anchored) ? owner.sub_y : 0.0f);
    const f32 x1 = x0 + static_cast<f32>(w);
    const f32 y1 = y0 + static_cast<f32>(h);

    const f32 u0 = static_cast<f32>(m_gpu.tex_flip_x ? (tu + 1) : tu);
    const f32 u1 = static_cast<f32>(m_gpu.tex_flip_x ? (tu + 1 - w) : (tu + w));
    const f32 v0 = static_cast<f32>(m_gpu.tex_flip_y ? (tv + 1) : tv);
    const f32 v1 = static_cast<f32>(m_gpu.tex_flip_y ? (tv + 1 - h) : (tv + h));

    const u8 cr = raw_tex ? 128u : static_cast<u8>(color_word & kByteMask);
    const u8 cg = raw_tex ? 128u : static_cast<u8>((color_word >> kByteShift) & kByteMask);
    const u8 cb = raw_tex ? 128u : static_cast<u8>((color_word >> kHalfShift) & kByteMask);
    const f32 z = field_proj.sprite_depth;

    const u32 first_v = static_cast<u32>(page.vertices.size());
    page.vertices.push_back({x0, y0, z, u0, v0, cr, cg, cb, 0u});
    page.vertices.push_back({x1, y0, z, u1, v0, cr, cg, cb, 0u});
    page.vertices.push_back({x0, y1, z, u0, v1, cr, cg, cb, 0u});
    page.vertices.push_back({x1, y1, z, u1, v1, cr, cg, cb, 0u});

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = 4u;
    prim.textured = textured;
    prim.semi = semi;
    prim.raw_tex = raw_tex;
    prim.tpage = m_gpu.cur_tpage;
    prim.clut = clut;
    prim.twin = m_gpu.cur_twin;
    prim.clip_x0 = static_cast<i16>(m_gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(m_gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(m_gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(m_gpu.area_end_y - page.origin_y);
    prim.viewport_clip = m_viewport_clip;
    prim.bucket = m_draw_bucket;
    prim.scene_layer = m_scene_layer;
    prim.owner_name = owner.name;
    prim.support_y = owner.has_world_pos ? owner.world_y : 0.0f;
    prim.battle_role = owner.battle_role;
    prim.owner_anchored = owner.anchored;
    prim.owner_raised = owner.raised;
    prim.owner_sprite = owner.sprite.active || owner.pose != 0u;
    prim.painted_shadow = owner.painted_shadow;
    page.prims.push_back(prim);
    return at;
}

void VideoBridge::EmitLineQuad(f32 x0, f32 y0, f32 x1, f32 y1, u32 c0, u32 c1, bool semi, i32 page_idx) {
    auto& page = m_pages[static_cast<usize>(page_idx)];
    const f32 dx = x1 - x0;
    const f32 dy = y1 - y0;
    const f32 len = std::hypot(dx, dy);
    f32 nx = 0.0f;
    f32 ny = 0.5f;
    if (len > 1e-4f) {
        nx = (-dy / len) * 0.5f;
        ny = (dx / len) * 0.5f;
    } else {
        x1 = x0 + 1.0f;
    }

    const u8 r0 = static_cast<u8>(c0 & kByteMask);
    const u8 g0 = static_cast<u8>((c0 >> kByteShift) & kByteMask);
    const u8 b0 = static_cast<u8>((c0 >> kHalfShift) & kByteMask);
    const u8 r1 = static_cast<u8>(c1 & kByteMask);
    const u8 g1 = static_cast<u8>((c1 >> kByteShift) & kByteMask);
    const u8 b1 = static_cast<u8>((c1 >> kHalfShift) & kByteMask);

    const u32 first_v = static_cast<u32>(page.vertices.size());
    page.vertices.push_back({x0 + nx, y0 + ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 + nx, y1 + ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});
    page.vertices.push_back({x0 - nx, y0 - ny, 0.0f, 0.0f, 0.0f, r0, g0, b0, 0u});
    page.vertices.push_back({x1 - nx, y1 - ny, 0.0f, 0.0f, 0.0f, r1, g1, b1, 0u});

    RecordedPrim prim{};
    prim.first_vertex = first_v;
    prim.vertex_count = 4u;
    prim.textured = false;
    prim.semi = semi;
    prim.tpage = m_gpu.cur_tpage;
    prim.twin = m_gpu.cur_twin;
    prim.clip_x0 = static_cast<i16>(m_gpu.area_start_x);
    prim.clip_y0 = static_cast<i16>(m_gpu.area_start_y - page.origin_y);
    prim.clip_x1 = static_cast<i16>(m_gpu.area_end_x);
    prim.clip_y1 = static_cast<i16>(m_gpu.area_end_y - page.origin_y);
    prim.viewport_clip = m_viewport_clip;
    prim.bucket = m_draw_bucket;
    prim.scene_layer = m_scene_layer;
    page.prims.push_back(prim);
}

i32 VideoBridge::DecodeLine(const u32* packets, i32 max_len, u8 code) {
    const bool gouraud = (code & 0x10u) != 0u;
    const bool polyline = (code & 0x08u) != 0u;
    const bool semi = (code & 0x02u) != 0u;

    std::array<i16, 16u> px{};
    std::array<i16, 16u> py{};
    std::array<u32, 16u> col{};
    usize count = 0u;
    i32 at = 1;

    if (!polyline) {
        col[0] = packets[0];
        if (at < max_len) {
            const u32 xy0 = packets[at++];
            px[0] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy0));
            py[0] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy0 >> kHalfShift));
            count = 1u;
        }
        col[1] = (gouraud && at < max_len) ? packets[at++] : packets[0];
        if (at < max_len) {
            const u32 xy1 = packets[at++];
            px[1] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy1));
            py[1] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy1 >> kHalfShift));
            count = 2u;
        }
    } else {
        u32 cur_color = packets[0];
        while (at < max_len) {
            if ((packets[at] & 0xF000F000u) == 0x50005000u) {
                ++at;
                break;
            }
            if (gouraud && count > 0u) {
                cur_color = packets[at++];
                if (at >= max_len || (packets[at] & 0xF000F000u) == 0x50005000u) {
                    if (at < max_len) ++at;
                    break;
                }
            }
            const u32 xy = packets[at++];
            if (count < px.size()) {
                px[count] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy));
                py[count] = static_cast<i16>(psx::compat::SignExtend<kCoordBits>(xy >> kHalfShift));
                col[count] = cur_color;
                ++count;
            }
        }
    }

    if (count < 2u || IsOffscreenDrawTarget()) return at;

    const i32 page_idx = ActiveDrawPageIndex();
    PreparePageForDraw(page_idx);
    const auto& page = m_pages[static_cast<usize>(page_idx)];
    const f32 off_x = static_cast<f32>(m_gpu.draw_offset_x);
    const f32 off_y = static_cast<f32>(m_gpu.draw_offset_y - page.origin_y);
    const i32 max_span_x = kVramW + (2 * psx::WidescreenHostExtraCols());

    for (usize i = 0u; i + 1u < count; ++i) {
        if (std::abs(static_cast<i32>(px[i + 1u]) - static_cast<i32>(px[i])) >= max_span_x ||
            std::abs(static_cast<i32>(py[i + 1u]) - static_cast<i32>(py[i])) >= kVramH) {
            continue;
        }
        EmitLineQuad(static_cast<f32>(px[i]) + off_x, static_cast<f32>(py[i]) + off_y,
                     static_cast<f32>(px[i + 1u]) + off_x, static_cast<f32>(py[i + 1u]) + off_y, col[i], col[i + 1u],
                     semi, page_idx);
    }
    return at;
}

i32 VideoBridge::PushPrim(const u32* packets, i32 max_len) {
    if (packets == nullptr || max_len <= 0) return 0;
    const auto code = static_cast<u8>((packets[0] >> kOpcodeShift) & kByteMask);
    switch (code & 0xE0u) {
    case 0x20u:
        return DecodePolygon(packets, max_len, code);
    case 0x40u:
        return DecodeLine(packets, max_len, code);
    case 0x60u:
        return DecodeRect(packets, max_len, code);
    default:
        return 1;
    }
}

void VideoBridge::FlushBuffer() {}

i32 VideoBridge::ExequeSync() {
    return 0;
}

psx::FrameInfo VideoBridge::GetFrameInfo() const {
    return m_gpu.Frame();
}

bool VideoBridge::CaptureSnapshot(std::vector<u8>& vram_out, std::vector<u8>& gpu_out) {
    if (!m_gpu.Encode(gpu_out)) return false;
    vram_out.resize(psx::kCanonicalVRAMBytes);
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(vram_out.data(), m_vram.data(), psx::kCanonicalVRAMBytes);
    } else {
        for (usize i = 0u; i < m_vram.size(); ++i) {
            psx::compat::WriteLe16(vram_out.data() + (i * sizeof(u16)), m_vram[i]);
        }
    }
    return true;
}

bool VideoBridge::ValidateSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) const noexcept {
    return psx::GPURegisters::Decode(vram_in, gpu_in).has_value();
}

bool VideoBridge::RestoreSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) {
    const auto regs = psx::GPURegisters::Decode(vram_in, gpu_in);
    if (!regs) return false;
    psx::compat::CopyLe16ToNative(vram_in, m_vram);
    m_gpu = *regs;
    ++m_vram_gen;
    m_page_gen.fill(m_vram_gen);
    m_clut_slot_gen.fill(m_vram_gen);
    m_last_vram_bg_gen = 0u;
    ++m_camera_cut_epoch;
    ++m_warp_epoch;
    return true;
}

void VideoBridge::ConfigureWidescreen(u32 viewport_w, u32 viewport_h, bool vanilla, bool wide_boss_framing) noexcept {
    if (vanilla || viewport_w == 0u || viewport_h == 0u) {
        psx::SetWidescreenVisibleExtraCols(0);
        psx::SetWidescreenHostExtraCols(0);
        psx::SetWideBossFraming(false);
        return;
    }
    const f32 aspect = static_cast<f32>(viewport_w) / static_cast<f32>(viewport_h);
    if (aspect <= kStandard4x3Aspect * kWidescreenDeadzone) {
        psx::SetWidescreenVisibleExtraCols(0);
        psx::SetWidescreenHostExtraCols(0);
        psx::SetWideBossFraming(false);
        return;
    }
    const f64 raw_extra = std::round(160.0 * (static_cast<f64>(aspect) / static_cast<f64>(kStandard4x3Aspect) - 1.0));
    const i32 vis_extra =
        std::clamp<i32>(std::isfinite(raw_extra) ? static_cast<i32>(raw_extra) : 0, 0, psx::kMaxWidescreenExtraCols);
    psx::SetWidescreenVisibleExtraCols(vis_extra);
    psx::SetWidescreenHostExtraCols(vis_extra > 0 ? (vis_extra + psx::kWidescreenRenderGuardCols) : 0);
    psx::SetWideBossFraming(wide_boss_framing && vis_extra > 0);
}

void VideoBridge::BeginFrame() noexcept {
    for (auto& page : m_pages) {
        page.started_this_frame = false;
    }
}

void VideoBridge::EndFrame() noexcept {
    ++m_frame_counter;
}

void VideoBridge::SubmitMovieFrame(const u8* rgba8, u32 width, u32 height, bool active) noexcept {
    m_movie_frame = {rgba8, width, height, active && rgba8 != nullptr && width > 0u && height > 0u};
}

void VideoBridge::ReadVram(u32 x, u32 y, u32 w, u32 h, u16* dst) const noexcept {
    if (dst == nullptr || w == 0u || h == 0u) return;
    const u32 cw = std::min<u32>(w, static_cast<u32>(kVramW));
    const u32 ch = std::min<u32>(h, static_cast<u32>(kVramH));
    for (u32 row = 0u; row < ch; ++row) {
        const usize vy = (y + row) & static_cast<u32>(kVramYMask);
        const u16* src_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
        for (u32 col = 0u; col < cw; ++col) {
            dst[(static_cast<usize>(row) * cw) + col] = src_row[(x + col) & static_cast<u32>(kVramXMask)];
        }
    }
}

void VideoBridge::EnsureWhiteTexture(const sdk::HostServiceTable& services) {
    if (m_white_uploaded || !sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return;
    static constexpr std::array<u8, 16u> kWhitePixels{
        255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u, 255u,
    };
    const sdk::TextureUpload tex{
        kWhiteTextureId, 2u, 2u, kWhitePixels.data(), kWhitePixels.size(), true, sdk::kTextureFormatRGBA8, 0u,
    };
    if (services.render->upload_texture(services.host, &tex)) {
        m_white_uploaded = true;
    }
}

void VideoBridge::DecodeTexturePageRgba8(u16 tpage, u16 clut, u32 twin, StpMaskMode mask_mode,
                                         psx::HiddenSlots hidden_slots, bool& out_has_stp0,
                                         bool& out_has_stp1) noexcept {
    const i32 page_x = static_cast<i32>(tpage & 0x0Fu) * 64;
    const i32 page_y = static_cast<i32>((tpage >> 4u) & 1u) * 256;
    const u32 bpp = (tpage >> 7u) & 3u;
    const i32 clut_x = static_cast<i32>(clut & 0x3Fu) * 16;
    const i32 clut_y = static_cast<i32>((clut >> 6u) & 0x1FFu);

    const i32 keep_u = static_cast<i32>(twin & kByteMask);
    const i32 keep_v = static_cast<i32>((twin >> 8u) & kByteMask);
    const i32 set_u = static_cast<i32>((twin >> 16u) & kByteMask);
    const i32 set_v = static_cast<i32>((twin >> 24u) & kByteMask);

    const u16* clut_row = m_vram.data() + (static_cast<usize>(clut_y & kVramYMask) * psx::kCanonicalVRAMWidth);
    u8* dst = m_tex_decode_scratch.data();
    bool has_stp0 = false;
    bool has_stp1 = false;

    const auto write_pixel = [&](u8* out, u16 px) noexcept {
        if (px == 0u) {
            out[0] = out[1] = out[2] = out[3] = 0u;
            return;
        }
        const bool stp = (px & 0x8000u) != 0u;
        has_stp0 |= !stp;
        has_stp1 |= stp;
        if ((mask_mode == StpMaskMode::Stp0Only && stp) || (mask_mode == StpMaskMode::Stp1Only && !stp)) {
            out[0] = out[1] = out[2] = out[3] = 0u;
            return;
        }
        out[0] = Expand5To8(px & 0x1Fu);
        out[1] = Expand5To8((px >> 5u) & 0x1Fu);
        out[2] = Expand5To8((px >> 10u) & 0x1Fu);
        out[3] = 255u;
    };

    if (bpp == 0u) {
        std::array<u16, 16u> pal{};
        for (i32 i = 0; i < 16; ++i) {
            pal[static_cast<usize>(i)] =
                hidden_slots.Contains(static_cast<u32>(i)) ? 0u : clut_row[(clut_x + i) & kVramXMask];
        }
        for (i32 v = 0; v < kPageDim; ++v) {
            const i32 ev = (v & keep_v) | set_v;
            const u16* src_row =
                m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth);
            u8* out_row = dst + (static_cast<usize>(v) * static_cast<usize>(kPageDim) * 4u);
            for (i32 u = 0; u < kPageDim; ++u) {
                const i32 eu = (u & keep_u) | set_u;
                const u16 packed = src_row[(page_x + (eu >> 2)) & kVramXMask];
                const u32 idx = (static_cast<u32>(packed) >> ((static_cast<u32>(eu) & 3u) << 2u)) & 0x0Fu;
                write_pixel(out_row + (static_cast<usize>(u) * 4u), pal[idx]);
            }
        }
    } else if (bpp == 1u) {
        std::array<u16, 256u> pal{};
        for (i32 i = 0; i < 256; ++i) {
            pal[static_cast<usize>(i)] =
                hidden_slots.Contains(static_cast<u32>(i)) ? 0u : clut_row[(clut_x + i) & kVramXMask];
        }
        const i32 byte_x_mask = (kVramW * 2) - 1;
        for (i32 v = 0; v < kPageDim; ++v) {
            const i32 ev = (v & keep_v) | set_v;
            const auto* src_bytes = reinterpret_cast<const u8*>(
                m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth));
            u8* out_row = dst + (static_cast<usize>(v) * static_cast<usize>(kPageDim) * 4u);
            for (i32 u = 0; u < kPageDim; ++u) {
                const i32 eu = (u & keep_u) | set_u;
                const u8 idx = src_bytes[((page_x << 1) + eu) & byte_x_mask];
                write_pixel(out_row + (static_cast<usize>(u) * 4u), pal[idx]);
            }
        }
    } else {
        for (i32 v = 0; v < kPageDim; ++v) {
            const i32 ev = (v & keep_v) | set_v;
            const u16* src_row =
                m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth);
            u8* out_row = dst + (static_cast<usize>(v) * static_cast<usize>(kPageDim) * 4u);
            for (i32 u = 0; u < kPageDim; ++u) {
                const i32 eu = (u & keep_u) | set_u;
                write_pixel(out_row + (static_cast<usize>(u) * 4u), src_row[(page_x + eu) & kVramXMask]);
            }
        }
    }

    out_has_stp0 = has_stp0;
    out_has_stp1 = has_stp1;
}

u16 VideoBridge::SampleVramTexelRgb555(u16 tpage, u16 clut, u32 twin, f32 u_f, f32 v_f) const noexcept {
    const i32 page_x = static_cast<i32>(tpage & 0x0Fu) * 64;
    const i32 page_y = static_cast<i32>((tpage >> 4u) & 1u) * 256;
    const u32 bpp = (tpage >> 7u) & 3u;
    const i32 u = std::clamp<i32>(static_cast<i32>(u_f), 0, kPageDim - 1);
    const i32 v = std::clamp<i32>(static_cast<i32>(v_f), 0, kPageDim - 1);
    const i32 eu = (u & static_cast<i32>(twin & kByteMask)) | static_cast<i32>((twin >> 16u) & kByteMask);
    const i32 ev = (v & static_cast<i32>((twin >> 8u) & kByteMask)) | static_cast<i32>((twin >> 24u) & kByteMask);
    const u16* src_row = m_vram.data() + (static_cast<usize>((page_y + ev) & kVramYMask) * psx::kCanonicalVRAMWidth);
    if (bpp >= 2u) return src_row[(page_x + eu) & kVramXMask];
    const i32 clut_x = static_cast<i32>(clut & 0x3Fu) * 16;
    const i32 clut_y = static_cast<i32>((clut >> 6u) & 0x1FFu);
    const u16* clut_row = m_vram.data() + (static_cast<usize>(clut_y & kVramYMask) * psx::kCanonicalVRAMWidth);
    if (bpp == 0u) {
        const u16 packed = src_row[(page_x + (eu >> 2)) & kVramXMask];
        const u32 idx = (static_cast<u32>(packed) >> ((static_cast<u32>(eu) & 3u) << 2u)) & 0x0Fu;
        return clut_row[(clut_x + static_cast<i32>(idx)) & kVramXMask];
    }
    const auto* src_bytes = reinterpret_cast<const u8*>(src_row);
    const u8 idx = src_bytes[((page_x << 1) + eu) & ((kVramW * 2) - 1)];
    return clut_row[(clut_x + static_cast<i32>(idx)) & kVramXMask];
}

sdk::ColorRGBA VideoBridge::SamplePrimEffectiveRgb(const DisplayPageBuffer& page,
                                                   const RecordedPrim& prim) const noexcept {
    f32 vr = 0.0f;
    f32 vg = 0.0f;
    f32 vb = 0.0f;
    f32 au = 0.0f;
    f32 av = 0.0f;
    const f32 inv_n = 1.0f / static_cast<f32>(prim.vertex_count);
    for (u8 i = 0u; i < prim.vertex_count; ++i) {
        const auto& rv = page.vertices[static_cast<usize>(prim.first_vertex) + i];
        vr += static_cast<f32>(rv.r);
        vg += static_cast<f32>(rv.g);
        vb += static_cast<f32>(rv.b);
        au += rv.u;
        av += rv.v;
    }
    vr *= inv_n;
    vg *= inv_n;
    vb *= inv_n;
    if (!prim.textured) return {vr, vg, vb, 1.0f};
    u16 px = SampleVramTexelRgb555(prim.tpage, prim.clut, prim.twin, au * inv_n, av * inv_n);
    if (px == 0u) {
        const auto& rv0 = page.vertices[prim.first_vertex];
        px = SampleVramTexelRgb555(prim.tpage, prim.clut, prim.twin, rv0.u, rv0.v);
        if (px == 0u) return {0.0f, 0.0f, 0.0f, 0.0f};
    }
    const f32 tr = static_cast<f32>(Expand5To8(px & 0x1Fu));
    const f32 tg = static_cast<f32>(Expand5To8((px >> 5u) & 0x1Fu));
    const f32 tb = static_cast<f32>(Expand5To8((px >> 10u) & 0x1Fu));
    if (prim.raw_tex) return {tr, tg, tb, 1.0f};
    return {std::min(255.0f, tr * (vr / 128.0f)), std::min(255.0f, tg * (vg / 128.0f)),
            std::min(255.0f, tb * (vb / 128.0f)), 1.0f};
}

const VideoBridge::TexCacheSlot* VideoBridge::ResolveTexture(const sdk::HostServiceTable& services, u16 tpage, u16 clut,
                                                             u32 twin, StpMaskMode mask_mode,
                                                             psx::HiddenSlots hidden_slots) {
    if (!sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return nullptr;

    const u32 tx = tpage & 0x0Fu;
    const u32 ty = (tpage >> 4u) & 1u;
    const u32 bpp = (tpage >> 7u) & 3u;
    const u64 key = MakeTextureKey(tpage, clut, twin, static_cast<u8>(mask_mode), hidden_slots);
    const u64 cur_page_gen = ComputePageGen(tx, ty, bpp >= 2u ? 2u : bpp);
    const u64 cur_clut_gen = ComputeClutGen(bpp >= 2u ? 2u : bpp, clut);

    u32 slot_idx = static_cast<u32>(kMaxTextureCacheSlots);
    if (const auto it = m_tex_by_key.find(key); it != m_tex_by_key.end()) {
        slot_idx = it->second;
        TexCacheSlot& slot = m_tex_slots[slot_idx];
        slot.last_used_frame = m_frame_counter;
        if (slot.page_gen == cur_page_gen && slot.clut_gen == cur_clut_gen) {
            ++m_tex_cache_hits;
            return &slot;
        }
    } else {
        // Allocate free slot or evict least-recently-used slot.
        u64 oldest_frame = std::numeric_limits<u64>::max();
        u32 lru_slot = 0u;
        for (u32 i = 0u; i < static_cast<u32>(kMaxTextureCacheSlots); ++i) {
            if (!m_tex_slots[i].occupied) {
                lru_slot = i;
                break;
            }
            if (m_tex_slots[i].last_used_frame < oldest_frame) {
                oldest_frame = m_tex_slots[i].last_used_frame;
                lru_slot = i;
            }
        }
        slot_idx = lru_slot;
        if (m_tex_slots[slot_idx].occupied) {
            m_tex_by_key.erase(m_tex_slots[slot_idx].key);
        }
        m_tex_by_key[key] = slot_idx;
    }

    bool has_stp0 = false;
    bool has_stp1 = false;
    DecodeTexturePageRgba8(tpage, clut, twin, mask_mode, hidden_slots, has_stp0, has_stp1);

    const u64 tex_id = kPsxTexIdBase + static_cast<u64>(slot_idx);
    const sdk::TextureUpload upload{
        tex_id,
        static_cast<u32>(kPageDim),
        static_cast<u32>(kPageDim),
        m_tex_decode_scratch.data(),
        m_tex_decode_scratch.size(),
        true,
        sdk::kTextureFormatRGBA8,
        0u,
    };
    if (!services.render->upload_texture(services.host, &upload)) return nullptr;

    TexCacheSlot& slot = m_tex_slots[slot_idx];
    slot.key = key;
    slot.tex_id = tex_id;
    slot.page_gen = cur_page_gen;
    slot.clut_gen = cur_clut_gen;
    slot.last_used_frame = m_frame_counter;
    slot.occupied = true;
    slot.has_stp0 = has_stp0;
    slot.has_stp1 = has_stp1;
    ++m_tex_cache_uploads;
    return &slot;
}

bool VideoBridge::UploadVramDisplayTexture(const sdk::HostServiceTable& services, bool rgb24, i32 disp_x, i32 disp_y,
                                           i32 disp_w, i32 disp_h) {
    if (!sdk::SupportsRender(&services) || services.render->upload_texture == nullptr) return false;
    const i32 w = std::clamp<i32>(disp_w, 1, 640);
    const i32 h = std::clamp<i32>(disp_h, 1, 480);
    const u64 bg_key = (static_cast<u64>(rgb24 ? 1u : 0u) << 48u) | (static_cast<u64>(disp_x & 0x3FF) << 32u) |
                       (static_cast<u64>(disp_y & 0x1FF) << 20u) | (static_cast<u64>(w) << 10u) | static_cast<u64>(h);
    if (m_last_vram_bg_gen == m_vram_gen && m_last_vram_bg_key == bg_key) {
        return true;
    }

    const usize total_bytes = static_cast<usize>(w) * static_cast<usize>(h) * 4u;
    m_display_rgba_scratch.resize(total_bytes);
    u8* dst = m_display_rgba_scratch.data();

    if (rgb24) {
        const i32 byte_stride = kVramW * 2;
        const i32 byte_mask = byte_stride - 1;
        const i32 start_byte = (disp_x & kVramXMask) * 2;
        for (i32 row = 0; row < h; ++row) {
            const usize vy = static_cast<usize>((disp_y + row) & kVramYMask);
            const auto* src_bytes = reinterpret_cast<const u8*>(m_vram.data() + (vy * psx::kCanonicalVRAMWidth));
            u8* out_row = dst + (static_cast<usize>(row) * static_cast<usize>(w) * 4u);
            for (i32 col = 0; col < w; ++col) {
                const i32 boff = start_byte + (col * 3);
                out_row[col * 4 + 0] = src_bytes[boff & byte_mask];
                out_row[col * 4 + 1] = src_bytes[(boff + 1) & byte_mask];
                out_row[col * 4 + 2] = src_bytes[(boff + 2) & byte_mask];
                out_row[col * 4 + 3] = 255u;
            }
        }
    } else {
        for (i32 row = 0; row < h; ++row) {
            const usize vy = static_cast<usize>((disp_y + row) & kVramYMask);
            const u16* src_row = m_vram.data() + (vy * psx::kCanonicalVRAMWidth);
            u8* out_row = dst + (static_cast<usize>(row) * static_cast<usize>(w) * 4u);
            for (i32 col = 0; col < w; ++col) {
                const u16 px = src_row[(disp_x + col) & kVramXMask];
                out_row[col * 4 + 0] = Expand5To8(px & 0x1Fu);
                out_row[col * 4 + 1] = Expand5To8((px >> 5u) & 0x1Fu);
                out_row[col * 4 + 2] = Expand5To8((px >> 10u) & 0x1Fu);
                out_row[col * 4 + 3] = 255u;
            }
        }
    }

    const sdk::TextureUpload upload{
        kDisplayVramTextureId,
        static_cast<u32>(w),
        static_cast<u32>(h),
        m_display_rgba_scratch.data(),
        total_bytes,
        true,
        sdk::kTextureFormatRGBA8,
        0u,
    };
    if (!services.render->upload_texture(services.host, &upload)) return false;
    m_last_vram_bg_gen = m_vram_gen;
    m_last_vram_bg_key = bg_key;
    return true;
}

void VideoBridge::SubmitEnvironmentAndAux(const sdk::HostServiceTable& services, const DisplayPageBuffer& page,
                                          u32 viewport_w, u32 viewport_h, bool vanilla, bool widescreen_active,
                                          f32 wide_margin, f32 vis_w, f32 base_h, const ChrysmLightAccum& chrysm) {
    const FieldEnvironment& fe = page.has_field_env ? page.field_env : m_last_field_env;
    const f32 vwf = static_cast<f32>(viewport_w);
    const f32 vhf = static_cast<f32>(viewport_h);

    sdk::SceneEnvironment env = MakeNeutralEnv(page.clear_color);
    env.sun_direction = {0.35f, 0.85f, 0.40f};
    env.sun_color = {1.0f, 0.96f, 0.88f, 1.0f};
    env.time_of_day = 12.0f;
    env.widescreen_mode = (!vanilla && widescreen_active) ? 1u : 0u;
    env.warp_epoch = m_warp_epoch;

    m_flush_lights.clear();
    m_flush_casters.clear();

    if (!vanilla && page.has_field_env && fe.region != SceneDefault) {
        env.hd_lighting = true;
        env.tonemap = sdk::kTonemapPbrNeutral;
        env.interior = !psx::ReceivesSunlight(fe.region);
        if ((fe.flags & SceneEnvFlagHasClock) != 0u) {
            constexpr f32 kTicksPerDay = 86400.0f;
            env.time_of_day = std::fmod(static_cast<f32>(fe.clock_tick) * 24.0f / kTicksPerDay, 24.0f);
        }
        const f32 sun_yaw = std::isfinite(fe.cam_yaw) ? fe.cam_yaw : 0.6f;
        env.sun_direction = {std::cos(sun_yaw) * 0.48f, 0.82f, std::sin(sun_yaw) * 0.48f};

        switch (fe.region) {
        case SceneMine:
            env.ambient_color = {0.56f, 0.60f, 0.70f, 1.0f};
            env.sun_color = {0.68f, 0.74f, 0.88f, 1.0f};
            break;
        case SceneWoods:
            env.ambient_color = {0.56f, 0.66f, 0.56f, 1.0f};
            env.sun_color = {1.0f, 0.94f, 0.78f, 1.0f};
            break;
        case SceneWater:
            env.ambient_color = {0.54f, 0.68f, 0.80f, 1.0f};
            env.sun_color = {1.0f, 0.97f, 0.90f, 1.0f};
            break;
        case SceneDesert:
            env.ambient_color = {0.72f, 0.62f, 0.48f, 1.0f};
            env.sun_color = {1.0f, 0.90f, 0.72f, 1.0f};
            env.weather_kind = 2u;
            env.weather_intensity = 0.25f;
            break;
        case SceneCamp:
            env.ambient_color = {0.50f, 0.40f, 0.34f, 1.0f};
            env.sun_color = {1.0f, 0.68f, 0.36f, 1.0f};
            env.presentation_phase = 2u;
            break;
        case SceneBattle:
            env.ambient_color = {0.54f, 0.56f, 0.64f, 1.0f};
            env.sun_color = {0.92f, 0.92f, 0.98f, 1.0f};
            env.presentation_phase = 1u;
            break;
        case SceneOutdoorBattle:
            env.ambient_color = {0.60f, 0.64f, 0.70f, 1.0f};
            env.sun_color = {1.0f, 0.95f, 0.86f, 1.0f};
            env.presentation_phase = 1u;
            break;
        case SceneRoad:
        case SceneMap:
        case SceneOutdoor:
        default:
            env.ambient_color = {0.58f, 0.63f, 0.70f, 1.0f};
            env.sun_color = {1.0f, 0.96f, 0.88f, 1.0f};
            break;
        }

        const auto map_screen_px = [&](f32 lx, f32 ly) noexcept -> sdk::Float2 {
            return {std::clamp((lx + wide_margin) / vis_w, 0.0f, 1.0f) * vwf,
                    std::clamp(ly / base_h, 0.0f, 1.0f) * vhf};
        };

        // Grounded actors render receiver-buffer boot-contact + directional shadows in light_ao_shadow.frag,
        // so leave m_flush_casters empty instead of emitting layer-1 CPU quads that terrain overwrites.

        // Chrysm crystal persistent violet bounce light (pixel coordinates).
        if ((fe.flags & SceneEnvFlagChrysm) != 0u && chrysm.weight > 0.0f) {
            const auto cpx = map_screen_px(chrysm.sum_wx / chrysm.weight, chrysm.sum_wy / chrysm.weight);
            const f32 ext_x = (std::max(0.0f, chrysm.max_x - chrysm.min_x) / vis_w) * vwf;
            const f32 ext_y = (std::max(0.0f, chrysm.max_y - chrysm.min_y) / base_h) * vhf;
            const f32 rad =
                std::clamp(std::max(0.34f * vhf, 0.75f * std::hypot(ext_x, ext_y)), 0.34f * vhf, 0.48f * vhf);
            const f32 cz = std::clamp(chrysm.sum_wz / chrysm.weight, kMinDepthNdc, kMaxDepthNdc);
            m_flush_lights.push_back(
                {cpx.x, cpx.y, cz, rad, 0.58f, 0.34f, 1.0f, 0.95f, sdk::kLightPriorityPersistentWorld, 0u});
        }

        // Dynamic local lights for active battle spells and warm camp/hearth regions (pixel coordinates).
        if ((fe.battle_visual_flags & SceneBattleVisSpellActive) != 0u &&
            (fe.flags & SceneEnvFlagNoEffectLight) == 0u) {
            const i16 lx =
                (fe.battle_visual_flags & SceneBattleVisTargetActor) != 0u ? fe.target_actor_x : fe.active_actor_x;
            const i16 ly =
                (fe.battle_visual_flags & SceneBattleVisTargetActor) != 0u ? fe.target_actor_y : fe.active_actor_y;
            const auto spx = map_screen_px(static_cast<f32>(lx), static_cast<f32>(ly));
            const auto col = ElementLightColor(fe.active_element_mask);
            m_flush_lights.push_back(
                {spx.x, spx.y, 0.25f, 0.34f * vhf, col.r, col.g, col.b, 1.25f, sdk::kLightPrioritySecondaryAccent, 0u});
        }
        if (fe.region == SceneCamp || fe.light_atlas == SceneAtlasCamp || fe.light_atlas == SceneAtlasHearth ||
            fe.light_atlas == SceneAtlasForge || fe.light_atlas == SceneAtlasMagma) {
            m_flush_lights.push_back({0.5f * vwf, 0.52f * vhf, 0.30f, 0.42f * vhf, 1.0f, 0.58f, 0.22f, 1.15f,
                                      sdk::kLightPriorityPersistentWorld, 0u});
        }
    }

    if (services.render->set_environment != nullptr) {
        (void)services.render->set_environment(services.host, &env);
    }
    (void)sdk::SubmitLocalLights(&services, m_flush_lights);
    (void)sdk::SubmitShadowCasters(&services, m_flush_casters);
}

void VideoBridge::FlushToEngine(const sdk::HostServiceTable* services, u32 viewport_w, u32 viewport_h, bool vanilla) {
    if (services != nullptr) {
        FlushToEngine(*services, viewport_w, viewport_h, vanilla);
    }
}

void VideoBridge::FlushToEngine(const sdk::HostServiceTable& services, u32 viewport_w, u32 viewport_h, bool vanilla) {
    if (!sdk::SupportsRender(&services)) return;
    const u32 vw = viewport_w > 0u ? viewport_w : 1280u;
    const u32 vh = viewport_h > 0u ? viewport_h : 720u;

    m_flush_vertices.clear();
    m_flush_indices.clear();
    m_flush_slices.clear();
    m_flush_meshes.clear();
    m_flush_meta.clear();
    m_flush_sprites.clear();

    const auto submit_empty_2d = [&](sdk::ColorRGBA clear) {
        if (sdk::SupportsPlay(&services) && services.draw_2d != nullptr) {
            const sdk::DrawList2D dl{clear, nullptr, 0u};
            (void)services.draw_2d(services.host, &dl);
        }
    };

    // 1. Display blanking (SetDispMask(0)).
    if (!m_gpu.disp_on && !m_movie_frame.active) {
        const sdk::SceneEnvironment blank_env = MakeNeutralEnv();
        if (services.render->set_environment != nullptr)
            (void)services.render->set_environment(services.host, &blank_env);
        if (services.render->draw_meshes != nullptr) (void)services.render->draw_meshes(services.host, nullptr, 0u);
        if (services.render->draw_sprites != nullptr) (void)services.render->draw_sprites(services.host, nullptr, 0u);
        if (sdk::SupportsDrawMeta(&services)) (void)services.render->submit_draw_meta(services.host, nullptr, 0u);
        submit_empty_2d(blank_env.clear_color);
        m_last_primitive_count = 0u;
        return;
    }

    // 2. Direct RGBA8 movie frame or 24-bit RGB PS1 display mode (Capcom logo & MDEC FMVs).
    if (m_movie_frame.active || m_gpu.display_rgb24) {
        u64 quad_tex_id = 0u;
        if (m_movie_frame.active && services.render->upload_texture != nullptr) {
            const usize byte_count =
                static_cast<usize>(m_movie_frame.width) * static_cast<usize>(m_movie_frame.height) * 4u;
            const sdk::TextureUpload tex{kMovieTextureId,
                                         m_movie_frame.width,
                                         m_movie_frame.height,
                                         m_movie_frame.rgba8,
                                         byte_count,
                                         false,
                                         sdk::kTextureFormatRGBA8,
                                         0u};
            if (services.render->upload_texture(services.host, &tex)) quad_tex_id = kMovieTextureId;
        }
        if (quad_tex_id == 0u &&
            UploadVramDisplayTexture(services, true, m_gpu.disp_x, m_gpu.disp_y, m_gpu.disp_w, m_gpu.disp_h)) {
            quad_tex_id = kDisplayVramTextureId;
        }

        const f32 host_aspect = static_cast<f32>(vw) / static_cast<f32>(vh);
        const bool pillarbox_in_wide = !vanilla && host_aspect > kStandard4x3Aspect;
        const f32 movie_w = pillarbox_in_wide ? std::min(1.0f, kStandard4x3Aspect / host_aspect) : 1.0f;

        const sdk::CameraView cam = MakeScreenCamera(m_camera_cut_epoch, !vanilla);
        if (services.render->set_camera != nullptr) (void)services.render->set_camera(services.host, &cam);

        const sdk::SceneEnvironment movie_env = MakeNeutralEnv();
        if (services.render->set_environment != nullptr)
            (void)services.render->set_environment(services.host, &movie_env);

        if (quad_tex_id != 0u) {
            m_flush_sprites.push_back(
                MakeScreenQuadSprite(0.5f * (1.0f - movie_w), movie_w, quad_tex_id, kLayerGameUi));
        }
        if (services.render->draw_meshes != nullptr) (void)services.render->draw_meshes(services.host, nullptr, 0u);
        if (services.render->draw_sprites != nullptr) {
            (void)services.render->draw_sprites(services.host, m_flush_sprites.data(), m_flush_sprites.size());
        }
        if (sdk::SupportsDrawMeta(&services)) (void)services.render->submit_draw_meta(services.host, nullptr, 0u);
        (void)sdk::SubmitLocalLights(&services, {});
        (void)sdk::SubmitShadowCasters(&services, {});
        submit_empty_2d(movie_env.clear_color);
        m_last_primitive_count = m_flush_sprites.size();
        return;
    }

    // 3. Select the completed display page buffer (handles both PutDispEnv-before-VSync and after-VSync).
    const i32 disp_page =
        (m_gpu.disp_h <= psx::GPURegisters::kDefaultHeight && m_gpu.disp_y >= psx::GPURegisters::kDefaultHeight) ? 1
                                                                                                                 : 0;
    i32 present_idx = m_last_drawn_page;
    if (m_pages[static_cast<usize>(present_idx)].prims.empty() &&
        !m_pages[static_cast<usize>(present_idx)].has_direct_vram_bg) {
        present_idx = disp_page;
    }
    DisplayPageBuffer& page = m_pages[static_cast<usize>(present_idx)];
    page.dirty_since_present = false;

    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    const f32 base_wf = static_cast<f32>(base_w);
    const f32 base_hf = static_cast<f32>(base_h);

    const bool force_4x3 =
        vanilla || (page.has_field_env && (page.field_env.flags & SceneEnvFlagStandard4x3Scene) != 0u);
    const f32 host_aspect = static_cast<f32>(vw) / static_cast<f32>(vh);
    const bool wide_viewport = !vanilla && host_aspect > (kStandard4x3Aspect * kWidescreenDeadzone);
    const bool widescreen_active = !force_4x3 && wide_viewport;
    const f32 effective_aspect = wide_viewport ? host_aspect : kStandard4x3Aspect;

    const f32 vis_w = wide_viewport ? (base_hf * effective_aspect) : base_wf;
    const f32 wide_margin = wide_viewport ? (0.5f * (vis_w - base_wf)) : 0.0f;

    if (page.has_field_env && (page.field_env.area_id != m_last_area_id || page.field_env.region != m_last_region)) {
        m_last_area_id = page.field_env.area_id;
        m_last_region = page.field_env.region;
        ++m_warp_epoch;
        ++m_camera_cut_epoch;
    }

    // Submit deterministic screen-aligned camera matching renderer_world_scene.cpp BuildCameraBasis.
    const sdk::CameraView cam = MakeScreenCamera(m_camera_cut_epoch, wide_viewport);
    if (services.render->set_camera != nullptr) (void)services.render->set_camera(services.host, &cam);

    EnsureWhiteTexture(services);

    // Optional direct 15-bit VRAM backdrop (for splash screens or LoadImage-to-display frames).
    const i32 bg_src_x = page.prims.empty() ? m_gpu.disp_x : 0;
    const i32 bg_src_y = page.prims.empty() ? m_gpu.disp_y : page.origin_y;
    if ((page.has_direct_vram_bg || page.prims.empty()) &&
        UploadVramDisplayTexture(services, false, bg_src_x, bg_src_y, base_w, base_h)) {
        const u32 bg_layer = (page.prims.empty() && !page.has_field_env) ? kLayerGameUi : 0u;
        m_flush_sprites.push_back(
            MakeScreenQuadSprite(wide_margin / vis_w, base_wf / vis_w, kDisplayVramTextureId, bg_layer));
    }

    const CameraFocals focals = ComputeCameraHalfFocals(kCameraFocal, effective_aspect);
    const f32 sx_4x3_min = wide_margin / vis_w;
    const f32 sx_4x3_max = (base_wf + wide_margin) / vis_w;
    const usize prim_total = page.prims.size();
    const bool is_chrysm_scene = !vanilla && page.has_field_env && (page.field_env.flags & SceneEnvFlagChrysm) != 0u;
    ChrysmLightAccum chrysm_accum{};

    const auto append_prim_pass = [&](const RecordedPrim& prim, u64 tex_id, u8 blend, bool semi_flag, u8 abr_mode,
                                      f32 alpha_val, f32 emissive_lift, u32 layer, const sdk::ScissorRect& scissor,
                                      const sdk::DrawMeta& meta, f32 fallback_depth, bool expand_wide_fade) {
        const bool can_merge = !m_flush_slices.empty() && m_flush_slices.back().proto.layer == layer &&
                               m_flush_slices.back().proto.texture_id == tex_id &&
                               m_flush_slices.back().proto.blend == blend &&
                               m_flush_slices.back().proto.semi_transparent == semi_flag &&
                               m_flush_slices.back().proto.abr_mode == abr_mode &&
                               SameScissor(m_flush_slices.back().proto.scissor, scissor) &&
                               SameMetaClass(m_flush_slices.back().meta, meta);

        if (!can_merge) {
            MeshBatchSlice slice{};
            slice.vertex_offset = m_flush_vertices.size();
            slice.index_offset = m_flush_indices.size();
            slice.proto.texture_id = tex_id;
            slice.proto.layer = layer;
            slice.proto.blend = blend;
            slice.proto.depth_test = false;
            slice.proto.depth_write = false;
            slice.proto.cutout = false;
            slice.proto.flash = false;
            slice.proto.abr_mode = abr_mode;
            slice.proto.semi_transparent = semi_flag;
            slice.proto.scissor = scissor;
            slice.meta = meta;
            m_flush_slices.push_back(slice);
        }

        auto& slice = m_flush_slices.back();
        const u32 local_base = static_cast<u32>(m_flush_vertices.size() - slice.vertex_offset);

        const sdk::Float3 normal = (meta.render_class == static_cast<u8>(sdk::RenderClass::Actor))
                                       ? sdk::Float3{0.0f, 0.35f, 0.94f}
                                       : sdk::Float3{0.0f, 1.0f, 0.0f};
        const auto lift_channel = [&](f32 c) noexcept -> f32 {
            return emissive_lift > 1.0f ? std::min(c * emissive_lift, std::max(c, kEmissiveLiftCap)) : c;
        };

        for (u8 i = 0u; i < prim.vertex_count; ++i) {
            const RecordedVertex& rv = page.vertices[static_cast<usize>(prim.first_vertex) + i];
            f32 sx = (rv.x + wide_margin) / vis_w;
            if (expand_wide_fade) {
                if (rv.x <= 1.0f)
                    sx = 0.0f;
                else if (rv.x >= base_wf - 1.0f)
                    sx = 1.0f;
            }
            const f32 sy = rv.y / base_hf;
            const f32 depth_ndc = MapViewZToDepthNdc(rv.view_z, fallback_depth);
            const sdk::Float3 world_pos = UnprojectScreenToWorld(sx, sy, depth_ndc, focals);

            sdk::ColorRGBA col{};
            if (prim.textured) {
                if (prim.raw_tex) {
                    col = {lift_channel(1.0f), lift_channel(1.0f), lift_channel(1.0f), alpha_val};
                } else {
                    col = {lift_channel(static_cast<f32>(rv.r) / 128.0f), lift_channel(static_cast<f32>(rv.g) / 128.0f),
                           lift_channel(static_cast<f32>(rv.b) / 128.0f), alpha_val};
                }
            } else {
                col = {lift_channel(static_cast<f32>(rv.r) / 255.0f), lift_channel(static_cast<f32>(rv.g) / 255.0f),
                       lift_channel(static_cast<f32>(rv.b) / 255.0f), alpha_val};
            }

            const sdk::Float2 uv =
                prim.textured ? sdk::Float2{rv.u * kInvPageDim, rv.v * kInvPageDim} : sdk::Float2{0.5f, 0.5f};

            m_flush_vertices.push_back(sdk::MeshVertex{world_pos, uv, col, normal});
        }

        if (prim.vertex_count == 3u) {
            m_flush_indices.push_back(local_base + 0u);
            m_flush_indices.push_back(local_base + 1u);
            m_flush_indices.push_back(local_base + 2u);
            slice.index_count += 3u;
        } else {
            m_flush_indices.push_back(local_base + 0u);
            m_flush_indices.push_back(local_base + 1u);
            m_flush_indices.push_back(local_base + 2u);
            m_flush_indices.push_back(local_base + 2u);
            m_flush_indices.push_back(local_base + 1u);
            m_flush_indices.push_back(local_base + 3u);
            slice.index_count += 6u;
        }
        slice.vertex_count += prim.vertex_count;
    };

    for (usize pi = 0u; pi < prim_total; ++pi) {
        const RecordedPrim& prim = page.prims[pi];
        if (prim.vertex_count < 3u || prim.vertex_count > 4u) continue;
        if (static_cast<usize>(prim.first_vertex) + prim.vertex_count > page.vertices.size()) continue;

        const u32 layer = LayerForPrimitive(prim.bucket, prim.scene_layer);
        const bool ui_bucket = IsUiLayer(layer);
        const u32 abr = (static_cast<u32>(prim.tpage) >> 5u) & 3u;
        const bool is_actor = prim.owner_anchored || prim.owner_sprite || prim.battle_role != 0u;
        const bool is_additive_effect = !ui_bucket && prim.semi && abr == 1u;

        // Compute horizontal bounds for widescreen fade expansion and wing staging metadata.
        f32 min_lx = page.vertices[prim.first_vertex].x;
        f32 max_lx = min_lx;
        f32 min_ly = page.vertices[prim.first_vertex].y;
        f32 max_ly = min_ly;
        f32 avg_vz = page.vertices[prim.first_vertex].view_z;
        for (u8 i = 1u; i < prim.vertex_count; ++i) {
            const auto& v = page.vertices[static_cast<usize>(prim.first_vertex) + i];
            min_lx = std::min(min_lx, v.x);
            max_lx = std::max(max_lx, v.x);
            min_ly = std::min(min_ly, v.y);
            max_ly = std::max(max_ly, v.y);
            avg_vz += v.view_z;
        }
        avg_vz /= static_cast<f32>(prim.vertex_count);

        // Expand full-screen untextured fades/washes to cover widescreen wings cleanly.
        const bool expand_wide_fade =
            widescreen_active && !prim.textured && !prim.viewport_clip &&
            (prim.bucket == psx::DrawBucket::TopFade || prim.bucket == psx::DrawBucket::Backdrop ||
             prim.bucket == psx::DrawBucket::EffectFront || prim.bucket == psx::DrawBucket::Effect) &&
            min_lx <= 1.0f && max_lx >= base_wf - 1.0f && min_ly <= 1.0f && max_ly >= base_hf - 1.0f;

        // Resolve sub-window or 4:3-clamped scissor rect.
        sdk::ScissorRect scissor{};
        const bool full_page_clip =
            prim.clip_x0 <= 0 && prim.clip_x1 >= base_w - 1 && prim.clip_y0 <= 0 && prim.clip_y1 >= base_h - 1;
        if ((prim.viewport_clip || force_4x3) && wide_viewport && full_page_clip) {
            const i32 sx0 = static_cast<i32>(std::floor(sx_4x3_min * static_cast<f32>(vw)));
            const i32 sx1 = static_cast<i32>(std::ceil(sx_4x3_max * static_cast<f32>(vw)));
            scissor = {std::clamp<i32>(sx0, 0, static_cast<i32>(vw)), 0,
                       std::max<i32>(0, std::min<i32>(sx1, static_cast<i32>(vw)) - sx0), static_cast<i32>(vh), true};
        } else if (!full_page_clip) {
            const bool full_width_clip =
                widescreen_active && !prim.viewport_clip && prim.clip_x0 <= 0 && prim.clip_x1 >= base_w - 1;
            const f32 nx0 =
                full_width_clip ? 0.0f : std::clamp((static_cast<f32>(prim.clip_x0) + wide_margin) / vis_w, 0.0f, 1.0f);
            const f32 ny0 = std::clamp(static_cast<f32>(prim.clip_y0) / base_hf, 0.0f, 1.0f);
            const f32 nx1 = full_width_clip
                                ? 1.0f
                                : std::clamp((static_cast<f32>(prim.clip_x1 + 1) + wide_margin) / vis_w, 0.0f, 1.0f);
            const f32 ny1 = std::clamp(static_cast<f32>(prim.clip_y1 + 1) / base_hf, 0.0f, 1.0f);
            const i32 px0 = static_cast<i32>(std::floor(nx0 * static_cast<f32>(vw)));
            const i32 py0 = static_cast<i32>(std::floor(ny0 * static_cast<f32>(vh)));
            const i32 px1 = static_cast<i32>(std::ceil(nx1 * static_cast<f32>(vw)));
            const i32 py1 = static_cast<i32>(std::ceil(ny1 * static_cast<f32>(vh)));
            scissor = {px0, py0, std::max<i32>(0, px1 - px0), std::max<i32>(0, py1 - py0), true};
        }

        // Monotonic painter's fallback depth (back-to-front: 0.90 -> 0.10) when no GTE view_z is present.
        const f32 frac = prim_total > 1u ? (static_cast<f32>(pi) / static_cast<f32>(prim_total - 1u)) : 0.0f;
        const f32 fallback_depth = 0.90f - (frac * 0.80f);

        // Detect luminous Chrysm crystal facets and bright additive effects (strictly bypassed in --vanilla).
        bool is_chrysm_facet = false;
        f32 emissive_lift = 1.0f;
        if (!vanilla && page.has_field_env && !ui_bucket && !expand_wide_fade &&
            (is_chrysm_scene || is_additive_effect)) {
            const sdk::ColorRGBA eff = SamplePrimEffectiveRgb(page, prim);
            if (is_chrysm_scene && !is_actor && prim.bucket != psx::DrawBucket::Backdrop) {
                const bool vivid_violet = (eff.b > eff.g + 16.0f && eff.b > 140.0f) ||
                                          (eff.b > 185.0f && eff.r > 165.0f && eff.b > eff.g + 8.0f);
                const bool bright_add = is_additive_effect && (eff.b > 120.0f || (eff.r + eff.g + eff.b) > 360.0f);
                if (vivid_violet || bright_add) {
                    is_chrysm_facet = true;
                    const f32 area = std::clamp((max_lx - min_lx) * (max_ly - min_ly), 4.0f, 4096.0f);
                    const f32 w = area * (std::max(eff.b, eff.r) / 255.0f);
                    chrysm_accum.sum_wx += 0.5f * (min_lx + max_lx) * w;
                    chrysm_accum.sum_wy += 0.5f * (min_ly + max_ly) * w;
                    chrysm_accum.sum_wz += MapViewZToDepthNdc(avg_vz, fallback_depth) * w;
                    chrysm_accum.weight += w;
                    chrysm_accum.min_x = std::min(chrysm_accum.min_x, min_lx);
                    chrysm_accum.max_x = std::max(chrysm_accum.max_x, max_lx);
                    chrysm_accum.min_y = std::min(chrysm_accum.min_y, min_ly);
                    chrysm_accum.max_y = std::max(chrysm_accum.max_y, max_ly);
                }
            }
            if (is_chrysm_facet || (is_additive_effect && std::max({eff.r, eff.g, eff.b}) >= 140.0f)) {
                emissive_lift = kEmissiveLift;
            }
        }

        // Build EngineDrawMeta classification.
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        const u64 stable_id =
            prim.owner_name != 0u
                ? prim.owner_name
                : ::core::Fnv1a64MixU64(::core::Fnv1a64MixU64(static_cast<u64>(layer), static_cast<u64>(prim.tpage)),
                                        static_cast<u64>(prim.clut));
        meta.draw_id = kDynamicMeshDrawIdTag | (stable_id & kDrawIdPayloadMask);
        meta.reserved = static_cast<u16>(prim.battle_role & 3u);
        meta.support_y = prim.support_y;

        if (ui_bucket) {
            meta.render_class = static_cast<u8>(sdk::RenderClass::UI);
            meta.flags = sdk::kDrawMetaFlagNoBloom;
        } else if (prim.bucket == psx::DrawBucket::Effect || prim.bucket == psx::DrawBucket::EffectFront ||
                   (prim.semi && (abr == 1u || abr == 2u))) {
            meta.render_class = static_cast<u8>(sdk::RenderClass::Effect);
            meta.flags = (is_additive_effect || is_chrysm_facet) ? sdk::kDrawMetaFlagNone : sdk::kDrawMetaFlagNoBloom;
        } else if (is_actor) {
            meta.render_class = static_cast<u8>(sdk::RenderClass::Actor);
            meta.flags = sdk::kDrawMetaFlagGrounded | sdk::kDrawMetaFlagNoBloom;
        } else if (prim.owner_raised) {
            meta.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
            meta.flags = sdk::kDrawMetaFlagOccluder | sdk::kDrawMetaFlagNoBloom;
        } else if (prim.is_scrolling_decal) {
            meta.render_class = static_cast<u8>(sdk::RenderClass::Water);
            meta.flags = sdk::kDrawMetaFlagNoBloom;
        } else {
            meta.render_class = static_cast<u8>(sdk::RenderClass::Terrain);
            meta.flags = is_chrysm_facet ? sdk::kDrawMetaFlagNone : sdk::kDrawMetaFlagNoBloom;
        }

        if (widescreen_active && !ui_bucket && (min_lx < 0.0f || max_lx > base_wf)) {
            meta.flags = static_cast<u8>(meta.flags | kDrawMetaFlagWidescreenStaged);
        }

        const psx::HiddenSlots hidden = vanilla ? psx::HiddenSlots{} : prim.painted_shadow;
        if (!prim.textured) {
            const u8 blend = prim.semi ? MapAbrToBlend(abr) : sdk::kBlendAlpha;
            const f32 alpha_val = prim.semi ? SemiVertexAlpha(abr) : 1.0f;
            append_prim_pass(prim, kWhiteTextureId, blend, prim.semi, static_cast<u8>(abr), alpha_val, emissive_lift,
                             layer, scissor, meta, fallback_depth, expand_wide_fade);
        } else if (!prim.semi) {
            if (const TexCacheSlot* slot =
                    ResolveTexture(services, prim.tpage, prim.clut, prim.twin, StpMaskMode::AllOpaque, hidden);
                slot != nullptr) {
                append_prim_pass(prim, slot->tex_id, sdk::kBlendAlpha, false, 0u, 1.0f, emissive_lift, layer, scissor,
                                 meta, fallback_depth, false);
            }
        } else {
            // PS1 semi-transparent textured primitive: STP=0 texels are opaque, STP=1 texels use ABR blend.
            const TexCacheSlot* stp1_slot =
                ResolveTexture(services, prim.tpage, prim.clut, prim.twin, StpMaskMode::Stp1Only, hidden);
            if (stp1_slot != nullptr) {
                if (stp1_slot->has_stp0) {
                    if (const TexCacheSlot* stp0_slot =
                            ResolveTexture(services, prim.tpage, prim.clut, prim.twin, StpMaskMode::Stp0Only, hidden);
                        stp0_slot != nullptr) {
                        append_prim_pass(prim, stp0_slot->tex_id, sdk::kBlendAlpha, false, 0u, 1.0f, emissive_lift,
                                         layer, scissor, meta, fallback_depth, false);
                    }
                }
                if (stp1_slot->has_stp1) {
                    append_prim_pass(prim, stp1_slot->tex_id, MapAbrToBlend(abr), true, static_cast<u8>(abr),
                                     SemiVertexAlpha(abr), emissive_lift, layer, scissor, meta, fallback_depth, false);
                }
            }
        }
    }

    SubmitEnvironmentAndAux(services, page, vw, vh, vanilla, widescreen_active, wide_margin, vis_w, base_hf,
                            chrysm_accum);

    // Resolve stable pointers into finalized vertex/index buffers right before ABI submission.
    m_flush_meshes.reserve(m_flush_slices.size());
    m_flush_meta.reserve(m_flush_slices.size());
    for (const auto& slice : m_flush_slices) {
        if (slice.vertex_count == 0u || slice.index_count == 0u) continue;
        sdk::MeshDraw draw = slice.proto;
        draw.vertices = m_flush_vertices.data() + slice.vertex_offset;
        draw.vertex_count = slice.vertex_count;
        draw.indices = m_flush_indices.data() + slice.index_offset;
        draw.index_count = slice.index_count;
        m_flush_meshes.push_back(draw);
        m_flush_meta.push_back(slice.meta);
    }

    if (services.render->draw_meshes != nullptr) {
        (void)services.render->draw_meshes(services.host, m_flush_meshes.empty() ? nullptr : m_flush_meshes.data(),
                                           m_flush_meshes.size());
    }
    if (services.render->draw_sprites != nullptr) {
        (void)services.render->draw_sprites(services.host, m_flush_sprites.empty() ? nullptr : m_flush_sprites.data(),
                                            m_flush_sprites.size());
    }
    if (sdk::SupportsDrawMeta(&services)) {
        (void)services.render->submit_draw_meta(services.host, m_flush_meta.empty() ? nullptr : m_flush_meta.data(),
                                                m_flush_meta.size());
    }
    submit_empty_2d(page.clear_color);
    m_last_primitive_count = prim_total;
}

} // namespace bof3::bridge
