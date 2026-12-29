#include <bof3/render/ui/widgets_render.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::scene {
namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kEnemyTexBaseId = 0x400000ULL;
constexpr u64 kAnimFrameTexNamespace = 0xA000'0000'0000'0000ULL;
constexpr u32 kAnimTexKindShift = 56u;
constexpr u32 kAnimTexSpriteShift = 24u;
constexpr u32 kAnimTexClipShift = 20u;
constexpr u32 kAnimTexFrameShift = 8u;
constexpr u64 kAnimTexKindMask = 0xFu;
constexpr u64 kAnimTexSpriteMask = 0xFFFF'FFFFu;
constexpr u64 kAnimTexClipMask = 0xFu;
constexpr u64 kAnimTexFrameMask = 0xFFFu;
constexpr u64 kAnimTexGenMask = 0xFFu;
constexpr u32 kAnimKindBattleEnemy = 3u;
constexpr u32 kAnimKindBattleParty = 4u;
constexpr u8 kAnimClipStatic = 0u;
constexpr u8 kAnimClipIdle = 1u;
constexpr u8 kAnimClipAttack = 2u;
constexpr usize kBattleSubmenuPageSize = 8u;
constexpr sdk::ColorRGBA kBattleClearColor{0.04f, 0.05f, 0.10f, 1.0f};
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr f32 kBattleCamCenter = 12.0f;
constexpr f32 kBattleEnemySpriteSize = 1.6f;
constexpr f32 kBattleLungeOffset = 0.9f;
constexpr usize kDragonSpriteBaseSlot = 34u;
constexpr usize kWhelpBattleSpriteSlot = 46u;
constexpr usize kAdultRyuBattleSlot = 51u;
constexpr usize kAdultNinaBattleSlot = 52u;
constexpr usize kKaiserDragonBattleSlot = 53u;
constexpr usize kAltDragonSpriteBaseSlot = 55u;
constexpr usize kDragonBaseFormCount = 9u;
constexpr f32 kBattleRingCenterX = 136.0f;
constexpr f32 kBattleRingCenterY = 104.0f;
constexpr usize kBattlePartyCardInlineCap = 8u;
constexpr u32 kPortraitActorMod = 7u;
constexpr sdk::ColorRGBA kHurtFlashColor{1.0f, 0.35f, 0.35f, 1.0f};
constexpr sdk::ColorRGBA kGuardTintColor{0.78f, 0.88f, 1.0f, 1.0f};
constexpr sdk::ColorRGBA kKoTintColor{0.55f, 0.55f, 0.62f, 0.65f};
constexpr f32 kBattleHurtRecoilZ = 0.35f;
constexpr f32 kVictoryHopHeight = 0.22f;
constexpr u32 kVictoryHopPeriod = 16u;
constexpr u32 kVictoryHopHalfPeriod = 8u;
constexpr u8 kEnemyDeathDissolveTicks = 18u;
constexpr f32 kBattleEnemySpacingX = 1.8f;
constexpr f32 kBattleEnemyOffsetZ = 1.6f;
constexpr f32 kBattlePartySpacingX = 1.4f;
constexpr f32 kBattlePartyOffsetZ = 1.4f;
constexpr f32 kBattleFormationZScale = 0.4f;
constexpr f32 kLogicalScreenW = 320.0f;
constexpr f32 kLogicalScreenH = 240.0f;
constexpr f32 kPopupHeadHeight = 1.15f;
constexpr f32 kPopupBounceHeightPx = 10.0f;
constexpr f32 kPopupBounceDuration = 14.0f;

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] Vec3 ComputeBattleEnemyWorldPos(const FieldMap* area, Vec3 arena_center, usize index, usize total_enemies,
                                              bool is_acting) noexcept {
    const f32 half_span = 0.5f * static_cast<f32>(total_enemies > 0u ? total_enemies - 1u : 0u);
    const f32 ex = arena_center.x + (static_cast<f32>(index) - half_span) * kBattleEnemySpacingX;
    const f32 ez = arena_center.z - kBattleEnemyOffsetZ + (is_acting ? kBattleLungeOffset : 0.0f);
    const f32 ey = (area != nullptr && !area->corner_heights.empty())
                       ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {ex, ez})
                       : arena_center.y;
    return {ex, ey, ez};
}

[[nodiscard]] Vec3 ComputeBattlePartyWorldPos(const FieldMap* area, Vec3 arena_center, battle::FormationId formation,
                                              usize index, usize total_party, bool is_acting) noexcept {
    const auto& layout = battle::CombatResolver::FormationSpec(formation);
    const f32 half_span = 0.5f * static_cast<f32>(total_party > 0u ? total_party - 1u : 0u);
    const f32 px = arena_center.x + (static_cast<f32>(index) - half_span) * kBattlePartySpacingX +
                   layout.MemberOffsetX(index) * 0.5f;
    const f32 pz = arena_center.z + kBattlePartyOffsetZ + layout.MemberOffsetZ(index) * kBattleFormationZScale -
                   (is_acting ? kBattleLungeOffset : 0.0f);
    const f32 py = (area != nullptr && !area->corner_heights.empty())
                       ? SampleTerrainHeight(area->width, area->height, area->corner_heights, {px, pz})
                       : arena_center.y;
    return {px, py, pz};
}

[[nodiscard]] Opt<Vec3> ResolveBattleActorWorldPos(const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                                                   BattlerId id) noexcept {
    for (usize i = 0u; i < battle.allies.size(); ++i) {
        if (battle.allies[i] == id) {
            return ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, battle.allies.size(), false);
        }
    }
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        if (battle.enemies[i] == id) {
            return ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), false);
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool ProjectWorldToLogical320x240(const field::FieldCamera& cam, Vec3 world_pos, u32 viewport_w,
                                                u32 viewport_h, Vec2& out_logical) noexcept {
    constexpr f32 kMinProjectDepth = 0.1f;
    constexpr f32 kLogicalEdgePad = 8.0f;
    constexpr f32 kRefAspect = 4.0f / 3.0f;
    const Vec3 eye = cam.EyePosition();
    const Vec3 fwd = math::Normalize(cam.Target() - eye);
    const Vec3 right = math::Normalize(math::Cross(fwd, Vec3{0.0f, 1.0f, 0.0f}));
    const Vec3 up = math::Cross(right, fwd);
    const Vec3 rel = world_pos - eye;
    const f32 vx = math::Dot(rel, right);
    const f32 vy = math::Dot(rel, up);
    const f32 vz = math::Dot(rel, fwd);
    if (vz <= kMinProjectDepth) return false;
    const f32 focal = field::FieldCamera::kRetailFocalLength;
    const f32 aspect = static_cast<f32>(std::max(1u, viewport_w)) / static_cast<f32>(std::max(1u, viewport_h));
    const f32 focal_x = aspect >= kRefAspect ? (focal / aspect) : (focal / kRefAspect);
    const f32 focal_y = aspect >= kRefAspect ? focal : (focal_x * aspect);
    const f32 norm_x = 0.5f + 0.5f * (vx / vz) * focal_x;
    const f32 norm_y = 0.5f - 0.5f * (vy / vz) * focal_y;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const f32 sx = canvas.W(1.0f);
    const f32 sy = canvas.H(1.0f);
    const f32 inv_w = sx > 1e-5f ? (1.0f / sx) : 0.0f;
    const f32 inv_h = sy > 1e-5f ? (1.0f / sy) : 0.0f;
    out_logical.x = std::clamp((norm_x - canvas.X(0.0f)) * inv_w, kLogicalEdgePad, kLogicalScreenW - kLogicalEdgePad);
    out_logical.y = std::clamp((norm_y - canvas.Y(0.0f)) * inv_h, kLogicalEdgePad, kLogicalScreenH - kLogicalEdgePad);
    return true;
}

[[nodiscard]] Vec3 ComputeDynamicBattleCameraTarget(const FieldMap* area, Vec3 arena_center, const BattleScene& battle,
                                                    u32 tick) noexcept {
    constexpr f32 kTargetBias = 0.30f;
    constexpr f32 kExecuteMidBias = 0.45f;
    constexpr f32 kShakeAmp = 0.14f;
    constexpr f32 kVictoryCamOffsetZ = 0.8f;
    Vec3 cam_target = arena_center;
    if (battle.phase == BattlePhase::Execute) {
        const auto a_pos = ResolveBattleActorWorldPos(area, arena_center, battle, battle.exec_actor);
        const auto t_pos = ResolveBattleActorWorldPos(area, arena_center, battle, battle.exec_target);
        if (a_pos.has_value() && t_pos.has_value()) {
            const Vec3 mid = (*a_pos + *t_pos) * 0.5f;
            cam_target = arena_center + (mid - arena_center) * kExecuteMidBias;
        }
        if (battle.hurt_flash_ticks > 0u) cam_target.x += ((tick & 1u) == 0u ? 1.0f : -1.0f) * kShakeAmp;
    } else if (IsBattleCommandPhase(battle.phase) && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
               !battle.ring.TargetAll()) {
        if (const auto t_pos = ResolveBattleActorWorldPos(area, arena_center, battle, battle.ring.SelectedTarget())) {
            cam_target = arena_center + (*t_pos - arena_center) * kTargetBias;
        }
    } else if (battle.phase == BattlePhase::Victory) {
        cam_target.z += kVictoryCamOffsetZ;
    }
    return cam_target;
}

struct SampledAnimFrame {
    const sim::RenderImage* image = nullptr;
    u32 sprite_id = 0u;
    u8 clip_id = kAnimClipStatic;
    u16 frame_idx = 0u;
};

[[nodiscard]] constexpr u64 MakeBattleAnimTextureId(u32 kind, u32 sprite_id, u8 clip_id, u16 frame_idx,
                                                    u8 generation) noexcept {
    return kAnimFrameTexNamespace | ((u64{kind} & kAnimTexKindMask) << kAnimTexKindShift) |
           ((u64{sprite_id} & kAnimTexSpriteMask) << kAnimTexSpriteShift) |
           ((u64{clip_id} & kAnimTexClipMask) << kAnimTexClipShift) |
           ((u64{frame_idx} & kAnimTexFrameMask) << kAnimTexFrameShift) | (u64{generation} & kAnimTexGenMask);
}

[[nodiscard]] u8 ContentGenerationTag(const GameContent& content) noexcept {
    const u64 h = ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(reinterpret_cast<uptr>(&content)) ^
                                                       (u64{content.enemies.size()} << 16u) ^
                                                       u64{content.party_animations.size()});
    return static_cast<u8>(h & kAnimTexGenMask);
}

[[nodiscard]] SampledAnimFrame SampleBattleEnemyFrame(const GameContent& content, u32 sprite_id, bool is_acting,
                                                      u32 anim_tick) noexcept {
    if (sprite_id < content.enemy_animations.size()) {
        const auto& clip =
            is_acting ? content.enemy_animations[sprite_id].attack : content.enemy_animations[sprite_id].idle;
        if (const sim::RenderImage* img = clip.Sample(anim_tick); img != nullptr) {
            return {img, sprite_id, is_acting ? kAnimClipAttack : kAnimClipIdle,
                    static_cast<u16>(img - clip.frames.data())};
        }
    }
    if (sprite_id < content.enemies.size()) return {&content.enemies[sprite_id], sprite_id, kAnimClipStatic, 0u};
    return {};
}

[[nodiscard]] sdk::ColorRGBA ResolveBattleTargetShimmer(u32 anim_tick) noexcept {
    constexpr f32 kShimmerSpeed = 0.28f;
    constexpr f32 kShimmerBoost = 0.72f;
    const f32 pulse = 0.5f + 0.5f * std::sin(static_cast<f32>(anim_tick) * kShimmerSpeed);
    const f32 lift = 1.0f + kShimmerBoost * pulse;
    return {lift, lift, lift, 1.0f};
}

[[nodiscard]] sdk::ColorRGBA ResolveBattleEnemyTint(bool alive, bool is_hurt, bool is_targeted, u8 death_ticks,
                                                    u32 anim_tick) noexcept {
    if (is_hurt) return kHurtFlashColor;
    if (!alive) {
        const f32 fade =
            1.0f - std::clamp(static_cast<f32>(death_ticks) / static_cast<f32>(kEnemyDeathDissolveTicks), 0.0f, 1.0f);
        constexpr f32 kDeathDissolveG = 0.38f;
        constexpr f32 kDeathDissolveB = 0.28f;
        return {1.0f, kDeathDissolveG, kDeathDissolveB, fade};
    }
    return is_targeted ? ResolveBattleTargetShimmer(anim_tick) : kWhiteColor;
}

void AppendBattleEnemies(const sdk::HostServiceTable* services, const GameContent& content, const FieldMap* area,
                         Vec3 arena_center, const BattleScene& battle, RenderScratch& scratch) {
    const u8 gen = ContentGenerationTag(content);
    scratch.sprites.reserve(scratch.sprites.size() + battle.enemy_defs.size());
    scratch.draw_meta.reserve(scratch.draw_meta.size() + battle.enemy_defs.size());
    for (usize i = 0u; i < battle.enemy_defs.size(); ++i) {
        const BattlerId eid = i < battle.enemies.size() ? battle.enemies[i] : kInvalidBattlerId;
        const auto* actor = battle.roster.Find(eid);
        const bool alive = (actor != nullptr && actor->vitals.Alive());
        const u8 death_ticks = i < battle.enemy_death_ticks.size() ? battle.enemy_death_ticks[i] : 0u;
        if (!alive && death_ticks >= kEnemyDeathDissolveTicks) continue;
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == eid && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == eid && battle.hurt_flash_ticks > 0u);
        const bool is_targeted = (!battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.SelectedTarget() == eid));
        const u32 sprite_id = battle.enemy_defs[i].sprite_id;
        const SampledAnimFrame sampled = SampleBattleEnemyFrame(content, sprite_id, is_acting, battle.anim_tick);
        if (sampled.image == nullptr) continue;
        const u64 tid = sampled.clip_id == kAnimClipStatic
                            ? (kEnemyTexBaseId + sprite_id)
                            : MakeBattleAnimTextureId(kAnimKindBattleEnemy, sampled.sprite_id, sampled.clip_id,
                                                      sampled.frame_idx, gen);
        UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *sampled.image);
        const Vec3 epos = ComputeBattleEnemyWorldPos(area, arena_center, i, battle.enemy_defs.size(), is_acting);
        const sdk::Float2 world_sz =
            ComputeSpriteWorldSize(sampled.image, kBattleEnemySpriteSize, kBattleEnemySpriteSize);
        scratch.sprites.push_back(
            sdk::SpriteDraw{{epos.x, epos.y, epos.z},
                            world_sz,
                            {0.5f, 1.0f},
                            {0.0f, 0.0f},
                            {1.0f, 1.0f},
                            ResolveBattleEnemyTint(alive, is_hurt, is_targeted, death_ticks, battle.anim_tick),
                            tid,
                            0u,
                            kSpriteLayer,
                            sdk::kBlendAlpha,
                            true,
                            false,
                            true,
                            false,
                            false});
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        constexpr u32 kEnemyDrawIdShift = 40u;
        meta.draw_id = tid ^ (u64{i + 1u} << kEnemyDrawIdShift);
        meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
        meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED);
        meta.support_y = std::isfinite(epos.y) ? epos.y : 0.0f;
        scratch.draw_meta.push_back(meta);
    }
}

[[nodiscard]] usize ResolveBattlePartySpriteSlot(const battle::BattleActor& actor, usize base_slot, bool adult_era,
                                                 bool whelp_solo) noexcept {
    if (actor.active_dragon.active) {
        if (actor.active_dragon.form == party::DragonSpliceId::TrueKaiser ||
            actor.active_dragon.form == party::DragonSpliceId::BerserkKaiser ||
            actor.active_dragon.form == party::DragonSpliceId::FailureKaiser) {
            return kKaiserDragonBattleSlot;
        }
        const auto form_idx = static_cast<usize>(actor.active_dragon.form);
        return (form_idx < kDragonBaseFormCount) ? (kDragonSpriteBaseSlot + form_idx)
                                                 : (kAltDragonSpriteBaseSlot + (form_idx % kDragonBaseFormCount));
    }
    if (whelp_solo && base_slot == 0u) return kWhelpBattleSpriteSlot;
    if (adult_era && base_slot == 0u) return kAdultRyuBattleSlot;
    if (adult_era && base_slot == 1u) return kAdultNinaBattleSlot;
    return kBattleSpriteBase + base_slot;
}

[[nodiscard]] SampledAnimFrame SampleBattlePartyFrame(const GameContent& content, usize battle_slot,
                                                      usize fallback_slot, bool attacking, u32 anim_tick) noexcept {
    const auto sample_anim = [&](usize idx) noexcept -> SampledAnimFrame {
        if (idx >= content.party_animations.size()) return {};
        const auto& anim = content.party_animations[idx];
        const auto& primary = attacking ? anim.attack : anim.idle;
        if (const sim::RenderImage* frame = primary.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
            return {frame, static_cast<u32>(idx), attacking ? kAnimClipAttack : kAnimClipIdle,
                    static_cast<u16>(frame - primary.frames.data())};
        }
        if (attacking) {
            if (const sim::RenderImage* frame = anim.idle.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
                return {frame, static_cast<u32>(idx), kAnimClipIdle, static_cast<u16>(frame - anim.idle.frames.data())};
            }
        }
        return {};
    };
    if (const auto sampled = sample_anim(battle_slot); sampled.image != nullptr) return sampled;
    if (battle_slot < content.sprites.size() && ValidImage(content.sprites[battle_slot])) {
        return {&content.sprites[battle_slot], static_cast<u32>(battle_slot), kAnimClipStatic, 0u};
    }
    if (const auto sampled = sample_anim(kBattleSpriteBase + fallback_slot); sampled.image != nullptr) return sampled;
    if (fallback_slot < content.sprites.size() && ValidImage(content.sprites[fallback_slot])) {
        return {&content.sprites[fallback_slot], static_cast<u32>(fallback_slot), kAnimClipStatic, 0u};
    }
    return {};
}

void AppendBattlePartySprites(const sdk::HostServiceTable* services, const GameContent& content, const FieldMap* area,
                              Vec3 arena_center, const BattleScene& battle, bool adult_era, bool whelp_solo,
                              RenderScratch& scratch) {
    constexpr f32 kBattlePartySpriteW = 1.2f;
    constexpr f32 kBattlePartySpriteH = 1.5f;
    const u8 gen = ContentGenerationTag(content);
    const usize count = battle.allies.size();
    scratch.sprites.reserve(scratch.sprites.size() + count);
    scratch.draw_meta.reserve(scratch.draw_meta.size() + count);
    for (usize i = 0u; i < count; ++i) {
        const BattlerId aid = battle.allies[i];
        const auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        const usize base_slot = ResolvePartySpriteSlot(actor->identity);
        const usize battle_slot = ResolveBattlePartySpriteSlot(*actor, base_slot, adult_era, whelp_solo);
        const bool is_acting =
            (battle.phase == BattlePhase::Execute && battle.exec_actor == aid && battle.exec_turn_ticks > 0u);
        const bool is_hurt = (battle.hurt_flash_entity == aid && battle.hurt_flash_ticks > 0u);
        const bool alive = actor->vitals.Alive();
        const SampledAnimFrame sampled =
            SampleBattlePartyFrame(content, battle_slot, base_slot, is_acting, battle.anim_tick);
        if (sampled.image == nullptr) continue;
        const u64 ptid = sampled.clip_id == kAnimClipStatic
                             ? (kSpriteTexBaseId + sampled.sprite_id)
                             : MakeBattleAnimTextureId(kAnimKindBattleParty, sampled.sprite_id, sampled.clip_id,
                                                       sampled.frame_idx, gen);
        UploadEnemyImageCached(services, scratch.uploaded_stamps, ptid, *sampled.image);
        const bool is_targeted = (battle.targeting_allies && battle.ring.Layer() == battle::RingLayer::TargetSelect &&
                                  (battle.ring.TargetAll() || battle.ring.SelectedTarget() == aid));
        sdk::ColorRGBA tint = kWhiteColor;
        if (!alive) {
            tint = kKoTintColor;
        } else if (is_hurt) {
            tint = kHurtFlashColor;
        } else if (is_targeted) {
            tint = ResolveBattleTargetShimmer(battle.anim_tick);
        } else if (actor->combatant.guarding) {
            tint = kGuardTintColor;
        }
        Vec3 ppos = ComputeBattlePartyWorldPos(area, arena_center, battle.formation, i, count, is_acting);
        if (is_hurt) ppos.z += kBattleHurtRecoilZ;
        if (battle.phase == BattlePhase::Victory && alive &&
            (battle.anim_tick % kVictoryHopPeriod) < kVictoryHopHalfPeriod) {
            ppos.y += kVictoryHopHeight;
        }
        scratch.sprites.push_back(
            sdk::SpriteDraw{{ppos.x, ppos.y, ppos.z},
                            ComputeSpriteWorldSize(sampled.image, kBattlePartySpriteW, kBattlePartySpriteH),
                            {0.5f, 1.0f},
                            {0.0f, 0.0f},
                            {1.0f, 1.0f},
                            tint,
                            ptid,
                            0u,
                            kSpriteLayer,
                            sdk::kBlendAlpha,
                            true,
                            false,
                            true,
                            false,
                            false});
        sdk::DrawMeta meta{};
        meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
        constexpr u32 kPartyDrawIdShift = 44u;
        meta.draw_id = ptid ^ (u64{i + 1u} << kPartyDrawIdShift);
        meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
        meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED);
        meta.support_y = std::isfinite(ppos.y) ? ppos.y : 0.0f;
        scratch.draw_meta.push_back(meta);
    }
}

void RenderProjectedBattleTargetCursors(const BattleScene& battle, const FieldMap* area, Vec3 arena_center,
                                        const field::FieldCamera& battle_cam, const ui::RetailUiPresenter& presenter,
                                        ui::UiDrawBatch& out, u32 tick, u32 viewport_w, u32 viewport_h) {
    constexpr f32 kCursorSizePx = 12.0f;
    constexpr f32 kCursorOffsetX = 18.0f;
    constexpr f32 kCursorHeightY = 0.85f;
    const auto canvas = ui::UICanvas::MakeCanvas(viewport_w, viewport_h);
    const auto draw_at = [&](BattlerId id) {
        Vec2 lpos{kBattleRingCenterX, kBattleRingCenterY};
        if (const auto wpos = ResolveBattleActorWorldPos(area, arena_center, battle, id)) {
            (void)ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kCursorHeightY, wpos->z}, viewport_w,
                                               viewport_h, lpos);
        }
        presenter.DrawHandCursor(out, canvas, lpos.x - kCursorOffsetX, lpos.y, kCursorSizePx, tick,
                                 ui::kDefaultCursorLayer);
    };
    const Span<const BattlerId> pool = battle.targeting_allies ? Span<const BattlerId>{battle.allies}
                                                               : Span<const BattlerId>{battle.living_enemy_pool};
    if (battle.ring.TargetAll()) {
        for (const BattlerId id : pool) {
            const auto* actor = battle.roster.Find(id);
            if (actor != nullptr && actor->vitals.Alive()) draw_at(id);
        }
        return;
    }
    if (const BattlerId selected = battle.ring.SelectedTarget(); selected.Valid()) draw_at(selected);
}

[[nodiscard]] StrView ResolvePartyStatusTag(const battle::BattleActor& actor) noexcept {
    if (actor.active_dragon.active) return "DRG";
    if (actor.ailments.mask != 0u) {
        if ((actor.ailments.mask & kBattleStatusSleeping) != 0u) return "SLP";
        if ((actor.ailments.mask & kBattleStatusParalyzed) != 0u) return "PRL";
        if ((actor.ailments.mask & kBattleStatusConfused) != 0u) return "CNF";
        if ((actor.ailments.mask & kBattleStatusBlind) != 0u) return "BLD";
        if ((actor.ailments.mask & kBattleStatusPoisoned) != 0u) return "PSN";
    }
    return {};
}

void BuildBattlePartyCards(const BattleScene& battle, usize active_actor_index,
                           ::core::SmallVector<battle::BattlePartyCardView, kBattlePartyCardInlineCap>& cards) {
    cards.clear();
    for (const BattlerId aid : battle.allies) {
        const auto* actor = battle.roster.Find(aid);
        if (actor == nullptr) continue;
        const usize slot = cards.size();
        battle::BattlePartyCardView c{};
        c.name = actor->identity.name[0] != '\0' ? StrView{actor->identity.name.data()} : StrView{"Ryu"};
        c.actor_id = actor->identity.character_id % kPortraitActorMod;
        c.hp = actor->vitals.hp;
        c.ap = actor->vitals.ap;
        c.max_hp = std::max<i64>(1, actor->stats.max_hp);
        c.max_ap = std::max<i64>(1, actor->stats.max_ap);
        c.guarding = actor->combatant.guarding;
        c.status_tag = ResolvePartyStatusTag(*actor);
        c.active_turn = (slot == active_actor_index);
        cards.push_back(c);
    }
}

[[nodiscard]] StrView ResolveBattleTargetBanner(const BattleScene& battle,
                                                Span<const battle::BattlePartyCardView> cards) noexcept {
    if (!battle.banner.empty()) return battle.banner;
    if (!IsBattleCommandPhase(battle.phase) || battle.ring.Layer() != battle::RingLayer::TargetSelect) return {};
    if (battle.ring.TargetAll()) return battle.targeting_allies ? "All Allies" : "All Enemies";
    if (battle.targeting_allies) {
        const usize idx = battle.ring.TargetCursor();
        return idx < cards.size() ? cards[idx].name : StrView{};
    }
    const BattlerId sel = battle.ring.SelectedTarget();
    for (usize i = 0u; i < battle.enemies.size() && i < battle.enemy_defs.size(); ++i) {
        if (battle.enemies[i] == sel) return battle.enemy_defs[i].name;
    }
    return {};
}

} // namespace

f32 ComputeWideBossFramingShiftPx(u32 extra_cols, bool eligible) noexcept {
    constexpr f32 kShiftThresholdCols = 16.0f;
    constexpr f32 kMaxShiftPx = 22.0f;
    return eligible ? std::clamp(static_cast<f32>(extra_cols) - kShiftThresholdCols, 0.0f, kMaxShiftPx) : 0.0f;
}

void SceneHost::RenderBattleScene(const sdk::HostServiceTable* services, const BattleScene& battle, f64 alpha) const {
    constexpr f32 kBaseAspect4x3 = 4.0f / 3.0f;
    constexpr f32 kWideDeadzone = 1.025f;
    constexpr u32 kMaxWideExtraCols = 368u;
    constexpr f32 kPxToWorldX = 1.0f / 28.444444f;

    auto& render = m_render_subhost->scratch;
    auto& ui_presenter = m_render_subhost->ui_presenter;
    Vec3 arena_center =
        m_return_location.valid ? m_return_location.position : Vec3{kBattleCamCenter, 0.0f, kBattleCamCenter};
    const f32 aspect = static_cast<f32>(std::max(1u, m_viewport_w)) / static_cast<f32>(std::max(1u, m_viewport_h));
    u32 extra_cols = 0u;
    if (aspect > kBaseAspect4x3 * kWideDeadzone) {
        const f64 raw = std::round(160.0 * (static_cast<f64>(aspect) / static_cast<f64>(kBaseAspect4x3) - 1.0));
        extra_cols =
            static_cast<u32>(std::clamp<i64>(std::isfinite(raw) ? static_cast<i64>(raw) : 0, 0, kMaxWideExtraCols));
    }
    const bool boss_framing_eligible = battle.scripted && battle.enemy_defs.size() == 1u;
    const f32 boss_shift_px = ComputeWideBossFramingShiftPx(extra_cols, boss_framing_eligible);
    if (boss_shift_px != 0.0f) {
        arena_center.x += boss_shift_px * kPxToWorldX;
    }

    field::FieldCamera battle_cam{};
    battle_cam.Reset(
        ComputeDynamicBattleCameraTarget(m_current_area, arena_center, battle, static_cast<u32>(m_tick_count)));
    if (m_current_area != nullptr) {
        RenderFieldAreaGeometry(services, *m_current_area, m_current_area_index, battle_cam, nullptr, true, alpha);
    } else {
        render.meshes.clear();
        render.draw_meta.clear();
    }
    FlushEmitterAndSubmitMeshes(services, battle.vfx_emitter, render);
    if (sdk::SupportsRender(services) && m_content != nullptr) {
        const bool adult_era = m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip);
        const bool whelp = m_active_scenario_id == story::Id(story::Chapter::DaunaMine) && m_roster.ActiveCount() <= 1u;
        AppendBattleEnemies(services, *m_content, m_current_area, arena_center, battle, render);
        AppendBattlePartySprites(services, *m_content, m_current_area, arena_center, battle, adult_era, whelp, render);
    }

    render.ui_batch.Clear();
    const ui::WindowSkin skin = ActiveWindowSkin();
    const u32 tick = static_cast<u32>(m_tick_count);
    if (IsBattleCommandPhase(battle.phase) && !battle.submenu_open) {
        if (battle.ring.Layer() == battle::RingLayer::TargetSelect) {
            RenderProjectedBattleTargetCursors(battle, m_current_area, arena_center, battle_cam, ui_presenter,
                                               render.ui_batch, tick, m_viewport_w, m_viewport_h);
        } else {
            ui::RenderCommandRing(battle.ring, ui_presenter, render.ui_batch, kBattleRingCenterX, kBattleRingCenterY,
                                  skin, tick, m_viewport_w, m_viewport_h);
        }
    }

    ::core::SmallVector<battle::BattlePartyCardView, kBattlePartyCardInlineCap> cards{};
    BuildBattlePartyCards(battle, battle.active_actor_index, cards);
    constexpr usize kMaxBattlePopups = 16u;
    std::array<battle::BattleDamagePopup, kMaxBattlePopups> popup_views{};
    const usize popup_count = std::min(battle.popups.size(), popup_views.size());
    for (usize i = 0u; i < popup_count; ++i) {
        popup_views[i] = battle.popups[i].popup;
        if (const auto wpos =
                ResolveBattleActorWorldPos(m_current_area, arena_center, battle, battle.popups[i].target)) {
            Vec2 lpos{};
            if (ProjectWorldToLogical320x240(battle_cam, {wpos->x, wpos->y + kPopupHeadHeight, wpos->z}, m_viewport_w,
                                             m_viewport_h, lpos)) {
                const f32 t = std::min(1.0f, static_cast<f32>(battle.popups[i].age_ticks) / kPopupBounceDuration);
                popup_views[i].logical_x = lpos.x;
                popup_views[i].logical_y = lpos.y - std::sin(t * math::kPi) * kPopupBounceHeightPx;
            }
        }
    }

    const usize total_entries = battle.submenu_entries.size();
    const usize win_start =
        battle.submenu_cursor >= kBattleSubmenuPageSize ? (battle.submenu_cursor - kBattleSubmenuPageSize + 1u) : 0u;
    const usize win_len =
        win_start < total_entries ? std::min<usize>(kBattleSubmenuPageSize, total_entries - win_start) : 0u;

    battle::BattleHudView hud_view{};
    hud_view.party = Span<const battle::BattlePartyCardView>{cards.data(), cards.size()};
    hud_view.popups = Span<const battle::BattleDamagePopup>{popup_views.data(), popup_count};
    hud_view.banner = ResolveBattleTargetBanner(battle, hud_view.party);
    hud_view.submenu.open = battle.submenu_open;
    hud_view.submenu.title = battle.submenu_title;
    hud_view.submenu.entries =
        win_len > 0u ? Span<const StrView>{battle.submenu_entries.data() + win_start, win_len} : Span<const StrView>{};
    hud_view.submenu.selected_index = battle.submenu_cursor >= win_start ? (battle.submenu_cursor - win_start) : 0u;
    ui::RenderBattleHud(ui_presenter, render.ui_batch, hud_view, skin, tick, m_viewport_w, m_viewport_h);
    RenderBattleOverlayWindows(battle, m_content, ui_presenter, render.ui_batch, skin, m_viewport_w, m_viewport_h);
    AppendScenePhaseHudOverlays(render.ui_batch);

    MergeUiBatch(render.ui_batch, render);
    render.chrome.clear_color = kBattleClearColor;
    Submit2DAndSprites(services, render, m_fade);
}

} // namespace bof3::scene
