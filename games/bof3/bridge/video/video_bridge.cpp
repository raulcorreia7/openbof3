#include "games/bof3/bridge/video/video_bridge.hpp"

#include "compat_platform.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <optional>
#include <type_traits>

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

constexpr usize kInitialPrimitives = 4096u;
constexpr usize kVerticesPerQuad = 4u;
constexpr usize kInitialSpriteCount = 256u;
constexpr f32 kByteChannelMax = 255.0f;
constexpr u8 kFlagTextured = 1u;
constexpr u8 kFlagSemi = 2u;
constexpr u8 kFlagRawTexture = 4u;
constexpr u8 kFlagViewportClip = 8u;
constexpr u8 kFlagScrollingDecal = 16u;
constexpr u8 kFlagOwnerAnchored = 32u;
constexpr u8 kFlagOwnerRaised = 64u;
constexpr u8 kFlagOwnerSprite = 128u;
constexpr u32 kCoordBits = 11u;
constexpr u32 kScenePageMagic = 0x56425031u; // "VBP1"
constexpr u8 kPageShadowSupport = 4u;
constexpr u8 kPageAuraPose = 8u;
constexpr u32 kMaxSavedVertices = 262144u;
constexpr u32 kMaxSavedPrims = 65536u;
constexpr usize kSavedVertexBytes = (sizeof(f32) * 5u) + (sizeof(u8) * 3u);
constexpr usize kSavedPrimBytes =
    sizeof(RecordedPrim::first_vertex) + sizeof(RecordedPrim::sprite_meta_idx) + sizeof(RecordedPrim::vertex_count) +
    sizeof(u8) + sizeof(RecordedPrim::tpage) + sizeof(RecordedPrim::clut) + sizeof(RecordedPrim::twin) +
    (sizeof(RecordedPrim::clip_x0) * 4u) + (sizeof(u8) * 2u) + sizeof(RecordedPrim::battle_role) +
    sizeof(RecordedPrim::owner_name) + sizeof(RecordedPrim::support_y) + sizeof(u32);
constexpr usize kSavedSupportBytes =
    sizeof(RecordedPrim::anchor_row) + sizeof(RecordedPrim::clearance) + sizeof(RecordedPrim::shadow_root);
constexpr usize kSavedSpriteMetaBytes =
    sizeof(psx::SpriteState::tick) + sizeof(psx::SpriteState::area) + sizeof(psx::SpriteState::section) +
    sizeof(psx::SpriteState::pose) + sizeof(psx::SpriteState::encounter) + sizeof(psx::SpriteState::action) +
    sizeof(psx::SpriteState::actor_state) + sizeof(psx::SpriteState::step_tick) + sizeof(u8) +
    sizeof(RecordedSpriteMeta::anchor_x) + sizeof(RecordedSpriteMeta::anchor_y) + sizeof(RecordedSpriteMeta::pose);

template <typename T> void AppendLe(std::vector<u8>& out, T value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if constexpr (std::endian::native == std::endian::big && std::is_integral_v<T> && sizeof(T) > 1u) {
        value = std::byteswap(value);
    }
    const usize at = out.size();
    out.resize(at + sizeof(T));
    std::memcpy(out.data() + at, &value, sizeof(T));
}

template <typename T> [[nodiscard]] bool ReadLe(std::span<const u8> in, usize& pos, T& value) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    if (sizeof(T) > in.size() - pos) return false;
    std::memcpy(&value, in.data() + pos, sizeof(T));
    pos += sizeof(T);
    if constexpr (std::endian::native == std::endian::big && std::is_integral_v<T> && sizeof(T) > 1u) {
        value = std::byteswap(value);
    }
    return true;
}

template <typename... Ts> void AppendAll(std::vector<u8>& out, Ts... values) {
    (AppendLe(out, values), ...);
}

template <typename... Ts> [[nodiscard]] bool ReadAll(std::span<const u8> in, usize& pos, Ts&... values) noexcept {
    return (ReadLe(in, pos, values) && ...);
}

[[nodiscard]] bool RestoreSupportRows(std::span<const u8> data, std::span<RecordedPrim> prims, u8 flags) noexcept {
    if ((flags & kPageShadowSupport) == 0u) return data.empty();
    usize pos = 0u;
    for (RecordedPrim& p : prims) {
        if (!ReadAll(data, pos, p.anchor_row, p.clearance, p.shadow_root)) return false;
        if (!std::isfinite(p.anchor_row) || !std::isfinite(p.clearance) || p.clearance < 0.0f) return false;
    }
    return pos == data.size();
}

// Store scalar fields, never padding or pointers. The displayed pose and the clock
// for the next draw page must survive a rewind together.
template <class Visitor> bool VisitAuraFields(auto& a, auto& clock, Visitor visit) {
    auto& p = a.pose;
    return visit(a.owner_key, a.stable_identity, a.screen_x, a.screen_y, a.view_z, a.rgb24, a.intensity,
                 a.secondary_strength, a.kind, a.is_enemy) &&
           visit(p.instance, p.scene_generation, p.action_serial, p.archetype, p.gene_mod, p.state, p.phase,
                 p.phase_progress, p.time_sec, p.facing, p.action) &&
           visit(clock.instance, clock.serial, clock.start, clock.release, clock.release_phase);
}

[[nodiscard]] bool RestoreAuraPage(std::span<const u8> data, DisplayPageBuffer& page, std::span<AuraEventClock> clocks,
                                   u8 flags) noexcept {
    if ((flags & kPageAuraPose) == 0u) return data.empty();
    usize pos = 0u;
    u8 count = 0u;
    if (!ReadLe(data, pos, count) || count > page.aura_anchors.size()) return false;
    for (auto& a : std::span{page.aura_anchors}.first(count)) {
        if (!ReadLe(data, pos, a.slot) || a.slot >= clocks.size()) return false;
        auto& clock = clocks[a.slot];
        if (!VisitAuraFields(a, clock, [&](auto&... fields) { return ReadAll(data, pos, fields...); })) return false;
        a.pose.owner = a.owner_key;
        if (!a.pose.Valid() || clock.release_phase >= Bof3AuraAnimPhase::Count || !std::isfinite(a.view_z) ||
            !std::isfinite(a.intensity) || !std::isfinite(a.secondary_strength))
            return false;
    }
    page.aura_count = count;
    return pos == data.size();
}

} // namespace

VideoBridge::VideoBridge() {
    m_gpu = kResetGpuRegisters;
    for (auto& page : m_pages) {
        page.vertices.reserve(kInitialPrimitives * kVerticesPerQuad);
        page.prims.reserve(kInitialPrimitives);
        page.sprite_metas.reserve(kInitialSpriteCount);
    }
    m_pages[0].origin_y = 0;
    m_pages[1].origin_y = psx::GPURegisters::kDefaultHeight;
}

void VideoBridge::Reset() {
    m_aura_clocks = {};
    m_motion.Reset();
    m_emitter.ResetSupport();
    m_gpu = kResetGpuRegisters;
    m_scene_layer = psx::SceneLayer::Inactive;
    m_draw_bucket = psx::DrawBucket::Unknown;
    m_viewport_clip = false;
    for (auto& page : m_pages) page.Clear();
    m_last_drawn_page = 0;
    m_restored_hold_frames = 0u;
}

void VideoBridge::HardReset() {
    Reset();
    m_vram.HardReset();
    m_movie_frame = {};
    ++m_camera_cut_epoch;
    ++m_warp_epoch;
}

void VideoBridge::SetSceneLayer(psx::SceneLayer layer, FieldEnvironment environment) {
    m_scene_layer = layer;
    if (layer == psx::SceneLayer::World) {
        m_current_field_env = environment;
        m_last_field_env = environment;
        if (!Gp0Decoder::IsOffscreenDrawTarget(m_gpu)) {
            auto& page = m_pages[static_cast<usize>(Gp0Decoder::ActiveDrawPageIndex(m_gpu))];
            // Display and draw pages can differ. Keep sockets on the page that owns the sprite cells.
            page.aura_count = 0u;
            if (m_policy.hd_lighting && !m_policy.IsVanilla() && environment.combatant_count > 0u) {
                for (auto anchor : CurrentBattleAuraAnchors()) {
                    m_aura_clocks[anchor.slot].Sample(anchor.pose, environment.frame);
                    page.aura_anchors[page.aura_count++] = anchor;
                }
            }
            page.field_env = environment;
            page.has_field_env = true;
            page.has_direct_vram_bg = false;
        }
    }
}

void VideoBridge::SetOffset(i32 x, i32 y) {
    m_gpu.draw_offset_x = psx::compat::SignExtend<kCoordBits>(static_cast<u32>(x));
    m_gpu.draw_offset_y = psx::compat::SignExtend<kCoordBits>(static_cast<u32>(y));
}

i32 VideoBridge::SelectPresentPageIndex() const noexcept {
    const i32 disp_page =
        (m_gpu.disp_h <= psx::GPURegisters::kDefaultHeight && m_gpu.disp_y >= psx::GPURegisters::kDefaultHeight) ? 1
                                                                                                                 : 0;
    const auto has_content = [&](i32 idx) noexcept {
        const auto& p = m_pages[static_cast<usize>(idx)];
        return !p.prims.empty() || p.has_direct_vram_bg;
    };
    if (has_content(m_last_drawn_page)) return m_last_drawn_page;
    if (has_content(disp_page)) return disp_page;
    if (m_restored_hold_frames > 0u && has_content(1 - disp_page)) return 1 - disp_page;
    return disp_page;
}

void VideoBridge::CaptureScene(std::vector<u8>& out) {
    out.clear();
    const DisplayPageBuffer& src = m_pages[static_cast<usize>(SelectPresentPageIndex())];
    const bool save_page = !src.prims.empty() || src.has_direct_vram_bg;
    constexpr usize kPageOverhead = 128u;
    constexpr usize kPrimBytes = kSavedPrimBytes + kSavedSupportBytes;
    out.reserve(sizeof(FieldEnvironment) +
                (save_page ? (kPageOverhead + src.vertices.size() * kSavedVertexBytes + src.prims.size() * kPrimBytes +
                              src.sprite_metas.size() * kSavedSpriteMetaBytes)
                           : 0u));
    out.resize(sizeof(FieldEnvironment));
    std::memcpy(out.data(), &m_last_field_env, sizeof(FieldEnvironment));
    if (!save_page) return;

    const u8 page_flags = static_cast<u8>((src.has_field_env ? 1u : 0u) | (src.has_direct_vram_bg ? 2u : 0u) |
                                          kPageShadowSupport | (src.aura_count != 0u ? kPageAuraPose : 0u));
    AppendAll(out, kScenePageMagic, static_cast<u32>(src.vertices.size()), static_cast<u32>(src.prims.size()),
              static_cast<u32>(src.sprite_metas.size()), src.origin_y, page_flags, src.clear_color.r, src.clear_color.g,
              src.clear_color.b, src.clear_color.a);
    const usize fe_at = out.size();
    out.resize(fe_at + sizeof(FieldEnvironment));
    std::memcpy(out.data() + fe_at, &src.field_env, sizeof(FieldEnvironment));

    for (const RecordedVertex& v : src.vertices) AppendAll(out, v.x, v.y, v.view_z, v.u, v.v, v.r, v.g, v.b);
    for (const RecordedPrim& p : src.prims) {
        const u8 pf = static_cast<u8>(
            (p.textured ? kFlagTextured : 0u) | (p.semi ? kFlagSemi : 0u) | (p.raw_tex ? kFlagRawTexture : 0u) |
            (p.viewport_clip ? kFlagViewportClip : 0u) | (p.is_scrolling_decal ? kFlagScrollingDecal : 0u) |
            (p.owner_anchored ? kFlagOwnerAnchored : 0u) | (p.owner_raised ? kFlagOwnerRaised : 0u) |
            (p.owner_sprite ? kFlagOwnerSprite : 0u));
        AppendAll(out, p.first_vertex, p.sprite_meta_idx, p.vertex_count, pf, p.tpage, p.clut, p.twin, p.clip_x0,
                  p.clip_y0, p.clip_x1, p.clip_y1, static_cast<u8>(p.bucket), static_cast<u8>(p.scene_layer),
                  p.battle_role, p.owner_name, p.support_y, PackHiddenSlots(p.painted_shadow));
    }
    for (const RecordedSpriteMeta& sm : src.sprite_metas) {
        AppendAll(out, sm.state.tick, sm.state.area, sm.state.section, sm.state.pose, sm.state.encounter,
                  sm.state.action, sm.state.actor_state, sm.state.step_tick, static_cast<u8>(sm.state.active ? 1u : 0u),
                  sm.anchor_x, sm.anchor_y, sm.pose);
    }
    // Preserve the original page prefix. Restored frames need the same ground anchors as live frames.
    for (const RecordedPrim& p : src.prims) AppendAll(out, p.anchor_row, p.clearance, p.shadow_root);
    if (src.aura_count == 0u) return;
    AppendLe(out, static_cast<u8>(src.aura_count));
    for (const auto& a : std::span{src.aura_anchors}.first(src.aura_count)) {
        AppendLe(out, a.slot);
        VisitAuraFields(a, m_aura_clocks[a.slot], [&](const auto&... fields) {
            AppendAll(out, fields...);
            return true;
        });
    }
}

namespace {
constexpr u32 kKnownPageFlags = 1u | 2u | kPageShadowSupport | kPageAuraPose;

[[nodiscard]] bool AllFinite(auto... fields) noexcept {
    return (std::isfinite(fields) && ...);
}

[[nodiscard]] bool ValidEnvironment(const FieldEnvironment& env) noexcept {
    return env.region <= SceneOutdoorBattle && env.combatant_count <= env.combatants.size() &&
           AllFinite(env.foot_view_z, env.cam_x, env.cam_y, env.cam_yaw, env.active_actor_view_z,
                     env.target_actor_view_z) &&
           std::ranges::all_of(env.combatants, [](const auto& actor) { return std::isfinite(actor.view_z); });
}

[[nodiscard]] bool ValidPrimitive(const RecordedPrim& p, const DisplayPageBuffer& page) noexcept {
    constexpr u8 kTriangleVertices = 3u;
    constexpr u8 kQuadVertices = 4u;
    return (p.vertex_count == kTriangleVertices || p.vertex_count == kQuadVertices) &&
           p.first_vertex <= page.vertices.size() && p.vertex_count <= page.vertices.size() - p.first_vertex &&
           (p.sprite_meta_idx == RecordedPrim{}.sprite_meta_idx || p.sprite_meta_idx < page.sprite_metas.size()) &&
           (p.bucket == psx::DrawBucket::Unknown || static_cast<u8>(p.bucket) < psx::kDrawBucketCount) &&
           p.scene_layer <= psx::SceneLayer::Overlay && std::isfinite(p.support_y);
}

[[nodiscard]] bool RestoreGeometry(std::span<const u8> in, DisplayPageBuffer& decoded, u8 flags) {
    usize pos = 0u;
    for (RecordedVertex& v : decoded.vertices) {
        if (!ReadAll(in, pos, v.x, v.y, v.view_z, v.u, v.v, v.r, v.g, v.b) || !AllFinite(v.x, v.y, v.view_z, v.u, v.v))
            return false;
    }
    for (RecordedPrim& p : decoded.prims) {
        u8 pf = 0u;
        u8 bkt = 0u;
        u8 sl = 0u;
        u32 hs = 0u;
        if (!ReadAll(in, pos, p.first_vertex, p.sprite_meta_idx, p.vertex_count, pf, p.tpage, p.clut, p.twin, p.clip_x0,
                     p.clip_y0, p.clip_x1, p.clip_y1, bkt, sl, p.battle_role, p.owner_name, p.support_y, hs)) {
            return false;
        }
        p.textured = (pf & kFlagTextured) != 0u;
        p.semi = (pf & kFlagSemi) != 0u;
        p.raw_tex = (pf & kFlagRawTexture) != 0u;
        p.viewport_clip = (pf & kFlagViewportClip) != 0u;
        p.is_scrolling_decal = (pf & kFlagScrollingDecal) != 0u;
        p.owner_anchored = (pf & kFlagOwnerAnchored) != 0u;
        p.owner_raised = (pf & kFlagOwnerRaised) != 0u;
        p.owner_sprite = (pf & kFlagOwnerSprite) != 0u;
        p.bucket = static_cast<psx::DrawBucket>(bkt);
        p.scene_layer = static_cast<psx::SceneLayer>(sl);
        if (!ValidPrimitive(p, decoded)) return false;
        if constexpr (std::endian::native == std::endian::big) hs = std::byteswap(hs);
        p.painted_shadow = std::bit_cast<psx::HiddenSlots>(hs);
    }
    for (RecordedSpriteMeta& sm : decoded.sprite_metas) {
        u8 active = 0u;
        if (!ReadAll(in, pos, sm.state.tick, sm.state.area, sm.state.section, sm.state.pose, sm.state.encounter,
                     sm.state.action, sm.state.actor_state, sm.state.step_tick, active, sm.anchor_x, sm.anchor_y,
                     sm.pose) ||
            active > 1u) {
            return false;
        }
        sm.state.active = active != 0u;
    }
    return RestoreSupportRows(in.subspan(pos), decoded.prims, flags);
}

[[nodiscard]] bool RestorePage(std::span<const u8> in, DisplayPageBuffer& decoded, std::span<AuraEventClock> clocks) {
    usize pos = 0u;
    u32 magic = 0u;
    u32 v_cnt = 0u;
    u32 p_cnt = 0u;
    u32 m_cnt = 0u;
    i32 origin_y = 0;
    u8 flags = 0u;
    if (!ReadAll(in, pos, magic, v_cnt, p_cnt, m_cnt, origin_y, flags, decoded.clear_color.r, decoded.clear_color.g,
                 decoded.clear_color.b, decoded.clear_color.a) ||
        magic != kScenePageMagic || v_cnt > kMaxSavedVertices || p_cnt > kMaxSavedPrims || m_cnt > kMaxSavedPrims ||
        (static_cast<u32>(flags) & ~kKnownPageFlags) != 0u || sizeof(FieldEnvironment) > in.size() - pos) {
        return false;
    }
    std::memcpy(&decoded.field_env, in.data() + pos, sizeof(FieldEnvironment));
    if (!ValidEnvironment(decoded.field_env) ||
        !AllFinite(decoded.clear_color.r, decoded.clear_color.g, decoded.clear_color.b, decoded.clear_color.a))
        return false;
    pos += sizeof(FieldEnvironment);
    decoded.origin_y = origin_y;
    decoded.has_field_env = (flags & 1u) != 0u;
    decoded.has_direct_vram_bg = (flags & 2u) != 0u;

    const usize support_bytes = (flags & kPageShadowSupport) != 0u ? kSavedSupportBytes : 0u;
    const usize expected_body = (static_cast<usize>(v_cnt) * kSavedVertexBytes) +
                                (static_cast<usize>(p_cnt) * (kSavedPrimBytes + support_bytes)) +
                                (static_cast<usize>(m_cnt) * kSavedSpriteMetaBytes);
    if (in.size() - pos < expected_body) return false;
    if (!RestoreAuraPage(in.subspan(pos + expected_body), decoded, clocks, flags)) return false;
    decoded.vertices.resize(v_cnt);
    decoded.prims.resize(p_cnt);
    decoded.sprite_metas.resize(m_cnt);
    return RestoreGeometry(in.subspan(pos, expected_body), decoded, flags);
}
} // namespace

std::function<void()> VideoBridge::StageScene(std::span<const u8> in) {
    if (in.size() < sizeof(FieldEnvironment)) return {};
    FieldEnvironment environment{};
    std::memcpy(&environment, in.data(), sizeof(environment));
    if (!ValidEnvironment(environment)) return {};

    std::optional<DisplayPageBuffer> page;
    decltype(m_aura_clocks) clocks{};
    const auto body = in.subspan(sizeof(environment));
    if (!body.empty() && !RestorePage(body, page.emplace(), clocks)) return {};

    return [this, environment, clocks, page = std::move(page)] mutable {
        m_motion.Reset();
        m_emitter.ResetSupport();
        m_aura_clocks = clocks;
        m_last_field_env = environment;
        m_current_field_env = environment;
        m_last_drawn_page = 0;
        m_restored_hold_frames = 0u;
        if (!page) {
            for (auto& current : m_pages) current.Clear();
            return;
        }
        // Both pages hold the saved scene across the first empty ordering tables.
        m_pages[0] = *page;
        m_pages[1] = std::move(*page);
        m_restored_hold_frames = static_cast<u8>(m_pages.size());
    };
}

void VideoBridge::RestoreScene(std::span<const u8> in) {
    if (auto commit = StageScene(in)) commit();
}

void VideoBridge::ClearImage(const psx::VideoRect& rect, u8 r, u8 g, u8 b) {
    const i32 w = std::clamp<i32>(rect.w, 0, kVramW);
    const i32 h = std::clamp<i32>(rect.h, 0, kVramH);
    if (w <= 0 || h <= 0) return;
    m_vram.FillRect(rect, r, g, b);

    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (rect.x <= 0 && rect.x + w >= base_w && h >= base_h) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && rect.y >= base_h) ? 1 : 0;
        auto& page = m_pages[static_cast<usize>(page_idx)];
        page.Clear();
        page.started_this_frame = true;
        page.dirty_since_present = true;
        page.origin_y = page_idx == 1 ? psx::GPURegisters::kDefaultHeight : 0;
        page.clear_color = {static_cast<f32>(r) / kByteChannelMax, static_cast<f32>(g) / kByteChannelMax,
                            static_cast<f32>(b) / kByteChannelMax, 1.0f};
        m_last_drawn_page = page_idx;
    }
}

void VideoBridge::LoadImage(const psx::VideoRect& rect, const u32* pixels) {
    if (!m_vram.LoadRect(rect, pixels)) return;
    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (!m_gpu.display_rgb24 && rect.x < base_w && rect.y < 2 * psx::GPURegisters::kDefaultHeight) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && rect.y >= base_h) ? 1 : 0;
        auto& page = m_pages[static_cast<usize>(page_idx)];
        page.has_direct_vram_bg = true;
        page.dirty_since_present = true;
        m_last_drawn_page = page_idx;
        m_restored_hold_frames = 0u;
    }
}

void VideoBridge::MoveImage(const psx::VideoRect& rect, u32 dst_x, u32 dst_y) {
    if (rect.w <= 0 || rect.h <= 0) return;
    m_vram.MoveRect(rect, dst_x, dst_y);
    const auto dx0 = static_cast<i32>(dst_x & kVramXMask);
    const auto dy0 = static_cast<i32>(dst_y & kVramYMask);
    const i32 base_w = m_gpu.disp_w > 0 ? m_gpu.disp_w : psx::kRetailViewportWidth;
    const i32 base_h = m_gpu.disp_h > 0 ? m_gpu.disp_h : psx::GPURegisters::kDefaultHeight;
    if (!m_gpu.display_rgb24 && dx0 < base_w && dy0 < 2 * psx::GPURegisters::kDefaultHeight) {
        const i32 page_idx = (base_h <= psx::GPURegisters::kDefaultHeight && dy0 >= base_h) ? 1 : 0;
        m_pages[static_cast<usize>(page_idx)].has_direct_vram_bg = true;
        m_pages[static_cast<usize>(page_idx)].dirty_since_present = true;
    }
}

i32 VideoBridge::PushPrim(const u32* packets, i32 max_len) {
    Gp0DecodeContext ctx{
        .gpu = m_gpu,
        .vram = m_vram,
        .pages = m_pages,
        .last_drawn_page = m_last_drawn_page,
        .restored_hold_frames = m_restored_hold_frames,
        .scene_layer = m_scene_layer,
        .draw_bucket = m_draw_bucket,
        .viewport_clip = m_viewport_clip,
    };
    return m_decoder.PushPrim(ctx, packets, max_len);
}

bool VideoBridge::CaptureSnapshot(std::vector<u8>& vram_out, std::vector<u8>& gpu_out) {
    if (!m_gpu.Encode(gpu_out)) return false;
    m_vram.CaptureSnapshot(vram_out);
    return true;
}

bool VideoBridge::RestoreSnapshot(std::span<const u8> vram_in, std::span<const u8> gpu_in) {
    const auto regs = psx::GPURegisters::Decode(vram_in, gpu_in);
    if (!regs) return false;
    m_motion.Reset();
    m_vram.RestoreSnapshot(vram_in);
    m_gpu = *regs;
    ++m_camera_cut_epoch;
    ++m_warp_epoch;
    return true;
}

namespace {
constexpr u64 kMaxDrawTicks = 3u;
constexpr f32 kMaxMotion = psx::GPURegisters::kDefaultHeight / 6.0f;

[[nodiscard]] u64 MotionId(const RecordedPrim& p) noexcept {
    if (p.scene_layer != psx::SceneLayer::World || p.bucket != psx::DrawBucket::FieldScene) return 0u;
    return p.owner_name;
}

[[nodiscard]] bool ContinuousField(const FieldEnvironment& prev, const FieldEnvironment& curr) noexcept {
    constexpr f32 kMaxYaw = 0.25f;
    return curr.frame - prev.frame == 1u && curr.area_id == prev.area_id && curr.region == prev.region &&
           curr.flags == prev.flags && std::abs(curr.cam_x - prev.cam_x) <= kMaxMotion &&
           std::abs(curr.cam_y - prev.cam_y) <= kMaxMotion && std::abs(curr.cam_yaw - prev.cam_yaw) <= kMaxYaw;
}
} // namespace

void FieldMotion::Reset() noexcept {
    m_last.Clear();
    m_interval = 0u;
}

void FieldMotion::Match(const RecordedPrim& prim, const DisplayPageBuffer& page) {
    const auto found = m_owners.find(MotionId(prim));
    if (found == m_owners.end() || found->second >= m_last.prims.size()) return;
    const auto& prev = m_last.prims[found->second];
    if (prev.owner_anchored != prim.owner_anchored) return;
    auto offsets = std::span(m_offsets).subspan(prim.first_vertex, prim.vertex_count);
    if (prim.owner_anchored) {
        // A pose change can replace all cells. Translate the current pose as one unit.
        if (prev.sprite_meta_idx >= m_last.sprite_metas.size() || prim.sprite_meta_idx >= page.sprite_metas.size())
            return;
        const auto& a = m_last.sprite_metas[prev.sprite_meta_idx];
        const auto& b = page.sprite_metas[prim.sprite_meta_idx];
        const Offset delta{static_cast<f32>(a.anchor_x - b.anchor_x), prev.anchor_row - prim.anchor_row};
        if (std::abs(delta.x) <= kMaxMotion && std::abs(delta.y) <= kMaxMotion) std::ranges::fill(offsets, delta);
        return;
    }
    // A model draw can reuse a byte offset for another face after culling.
    if (prev.vertex_count != prim.vertex_count || prev.tpage != prim.tpage || prev.textured != prim.textured) return;
    for (usize i = 0; i < prim.vertex_count; ++i) {
        const auto& a = m_last.vertices[prev.first_vertex + i];
        const auto& b = page.vertices[prim.first_vertex + i];
        const f32 depth = a.view_z > 0.0f && b.view_z > 0.0f ? a.view_z - b.view_z : 0.0f;
        const Offset delta{a.x - b.x, a.y - b.y, depth, a.sub_x - b.sub_x, a.sub_y - b.sub_y};
        if (std::abs(delta.x) > kMaxMotion || std::abs(delta.y) > kMaxMotion ||
            (prim.owner_raised && (a.u != b.u || a.v != b.v))) {
            std::ranges::fill(offsets, Offset{});
            return;
        }
        offsets[i] = delta;
    }
}

void FieldMotion::Advance(const DisplayPageBuffer& page, u64 tick) {
    const u64 elapsed = tick - m_tick;
    m_interval = elapsed <= kMaxDrawTicks && m_last.has_field_env && ContinuousField(m_last.field_env, page.field_env)
                     ? elapsed
                     : 0u;
    if (m_interval != 0u) {
        m_previous_environment = m_last.field_env;
        m_owners.clear();
        m_owners.reserve(m_last.prims.size());
        for (usize i = 0; i < m_last.prims.size(); ++i) {
            const auto& prim = m_last.prims[i];
            const u64 id = MotionId(prim);
            if (id == 0u) continue;
            const auto [it, inserted] = m_owners.try_emplace(id, i);
            if (!inserted && !prim.owner_anchored) it->second = m_last.prims.size();
        }
        m_offsets.assign(page.vertices.size(), {});
        for (const auto& prim : page.prims) Match(prim, page);
        m_sample = page;
    }
    m_last = page;
    m_tick = tick;
}

DisplayPageBuffer& FieldMotion::Sample(DisplayPageBuffer& page, PresentationTime time) {
    const auto& env = page.field_env;
    const bool interpolating = time.alpha >= 0.0 && time.alpha < 1.0;
    if (!interpolating || !page.has_field_env || page.has_direct_vram_bg || env.region == SceneBattle ||
        env.region == SceneOutdoorBattle) {
        Reset();
        return page;
    }
    if (page.dirty_since_present) {
        Advance(page, time.tick);
        page.dirty_since_present = false;
    }
    // A single field draw commonly spans two vblanks. Repeated extracts sample
    // the same endpoints, including the intervening vblank with no new page.
    const u64 age = time.tick - m_tick;
    if (age >= m_interval || page.vertices.size() != m_offsets.size() || page.prims.size() != m_sample.prims.size())
        return page;
    const f32 weight =
        1.0f - static_cast<f32>((static_cast<double>(age) + time.alpha) / static_cast<double>(m_interval));
    for (usize i = 0; i < m_sample.vertices.size(); ++i) {
        auto& v = m_sample.vertices[i];
        v.x = page.vertices[i].x + m_offsets[i].x * weight;
        v.y = page.vertices[i].y + m_offsets[i].y * weight;
        v.view_z = page.vertices[i].view_z + m_offsets[i].z * weight;
        v.sub_x = page.vertices[i].sub_x + m_offsets[i].sub_x * weight;
        v.sub_y = page.vertices[i].sub_y + m_offsets[i].sub_y * weight;
    }
    for (usize i = 0; i < m_sample.prims.size(); ++i) {
        auto& p = m_sample.prims[i];
        if (!p.owner_anchored || p.vertex_count == 0u) continue;
        const auto& delta = m_offsets[p.first_vertex];
        p.anchor_row = page.prims[i].anchor_row + delta.y * weight;
        if (p.sprite_meta_idx < m_sample.sprite_metas.size())
            m_sample.sprite_metas[p.sprite_meta_idx].motion_x = delta.x * weight;
    }
    auto& sampled = m_sample.field_env;
    const auto& prev = m_previous_environment;
    sampled.cam_x = std::lerp(env.cam_x, prev.cam_x, weight);
    sampled.cam_y = std::lerp(env.cam_y, prev.cam_y, weight);
    sampled.cam_yaw = std::lerp(env.cam_yaw, prev.cam_yaw, weight);
    // A poisoned field leader uses one combatant slot for the existing status aura.
    if (page.aura_count == 1u && std::abs(env.foot_x - prev.foot_x) <= kMaxMotion &&
        std::abs(env.foot_y - prev.foot_y) <= kMaxMotion) {
        auto& aura = m_sample.aura_anchors.front();
        aura.screen_x = static_cast<i16>(std::lround(std::lerp(env.foot_x, prev.foot_x, weight)));
        aura.screen_y = static_cast<i16>(std::lround(std::lerp(env.foot_y, prev.foot_y, weight)));
    }
    return m_sample;
}

void VideoBridge::FlushToEngine(const sdk::HostServiceTable& services, u32 viewport_w, u32 viewport_h,
                                const EnhancementPolicy& policy, PresentationTime time) {
    if (policy.IsVanilla() || VisualDiagnostics().vanilla || !m_gpu.disp_on || m_movie_frame.active ||
        m_gpu.display_rgb24)
        time = {};
    auto& page = m_motion.Sample(m_pages[static_cast<usize>(SelectPresentPageIndex())], time);
    const EmitFrameContext ctx{
        .gpu = m_gpu,
        .page = page,
        .last_field_env = m_last_field_env,
        .movie_frame = m_movie_frame,
        .viewport_w = viewport_w,
        .viewport_h = viewport_h,
        .policy = policy,
        .frame_counter = m_frame_counter,
        .camera_cut_epoch = m_camera_cut_epoch,
        .warp_epoch = m_warp_epoch,
        .last_area_id = m_last_area_id,
        .last_region = m_last_region,
        .last_primitive_count = m_last_primitive_count,
    };
    m_emitter.FlushToEngine(services, m_vram, ctx);
}

} // namespace bof3::bridge
