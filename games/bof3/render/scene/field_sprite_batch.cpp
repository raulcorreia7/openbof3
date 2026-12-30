#include <bof3/assets/schema/map_geometry.hpp>
#include <bof3/extras/field_light_zones.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::scene {

[[nodiscard]] bool IsChestOpened(const bof3::core::FlagBank& flags, u16 area_id, u32 placement_id) noexcept;
[[nodiscard]] f32 SampleVisualTerrainHeight(const FieldMap& area, const RenderScratch& scratch, Vec2 pos) noexcept;

namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr u8 kFacingMask = 7u;
constexpr u32 kSpriteLayer = 4u;
constexpr u64 kPlacementTexBaseId = 0x500000ULL;
constexpr u32 kAreaModelTexShift = 16u;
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
constexpr u32 kAnimKindFieldParty = 1u;
constexpr u32 kAnimKindPlacement = 2u;
constexpr u8 kAnimClipIdle = 1u;
constexpr u8 kAnimClipAttack = 2u;
constexpr u8 kAnimClipOpened = 3u;
constexpr u32 kPlacementIdLowMask = 0xFFFFu;
constexpr f32 kFacingOctantRad = math::kPi * 0.25f;
constexpr sdk::ColorRGBA kWhiteColor{1.0f, 1.0f, 1.0f, 1.0f};
constexpr f32 kPartySpriteHeight = 1.5f;
constexpr f32 kPlacementSpriteHeight = 1.4f;
constexpr usize kWhelpFieldBaseSlot = 43u;
constexpr u32 kFieldPartyDrawIdShift = 48u;
constexpr u64 kDrawIdLow48Mask = 0x0000'FFFF'FFFF'FFFFULL;
constexpr u32 kChestFlagBase = 512u;
constexpr u32 kChestFlagsPerArea = 32u;
constexpr u32 kChestSlotMask = 31u;

[[nodiscard]] sdk::DrawMeta MakeActorDrawMeta(u64 draw_id, f32 support_y, u8 extra_flags = 0u) noexcept {
    sdk::DrawMeta meta{};
    meta.struct_size = static_cast<u32>(sizeof(sdk::DrawMeta));
    meta.draw_id = draw_id;
    meta.render_class = static_cast<u8>(ENGINE_RENDER_CLASS_ACTOR);
    meta.flags = static_cast<u8>(ENGINE_DRAW_META_FLAG_NO_BLOOM | ENGINE_DRAW_META_FLAG_GROUNDED | extra_flags);
    meta.support_y = support_y;
    return meta;
}

[[nodiscard]] bool ValidImage(const sim::RenderImage& img) noexcept {
    const ByteSpan span = img.view.empty() ? ByteSpan{img.rgba.data(), img.rgba.size()} : img.view;
    return img.width > 0u && img.height > 0u &&
           span.size() == usize{img.width} * usize{img.height} * kRgbaBytesPerPixel;
}

[[nodiscard]] constexpr u64 MakeAnimFrameTextureId(u32 kind, u32 sprite_id, u8 clip_id, u16 frame_idx,
                                                   u8 generation) noexcept {
    return kAnimFrameTexNamespace | ((u64{kind} & kAnimTexKindMask) << kAnimTexKindShift) |
           ((u64{sprite_id} & kAnimTexSpriteMask) << kAnimTexSpriteShift) |
           ((u64{clip_id} & kAnimTexClipMask) << kAnimTexClipShift) |
           ((u64{frame_idx} & kAnimTexFrameMask) << kAnimTexFrameShift) | (u64{generation} & kAnimTexGenMask);
}

[[nodiscard]] u8 ContentGenerationTag(const GameContent* content) noexcept {
    if (content == nullptr) return 0u;
    const u64 h = ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(reinterpret_cast<uptr>(content)) ^
                                                       (u64{content->sprites.size()} << kAreaModelTexShift) ^
                                                       u64{content->party_animations.size()});
    return static_cast<u8>(h & kAnimTexGenMask);
}

[[nodiscard]] u8 AreaGenerationTag(const FieldMap& area, u32 area_index) noexcept {
    const u64 h =
        ankerl::unordered_dense::hash<u64>{}(static_cast<u64>(reinterpret_cast<uptr>(&area)) ^
                                             (u64{area_index} << kAreaModelTexShift) ^ u64{area.placements.size()});
    return static_cast<u8>(h & kAnimTexGenMask);
}

[[nodiscard]] usize ResolveFieldSpriteIndex(const GameContent& content, usize base_slot, CharacterForm form,
                                            u32 move_mode, bool facing_away, u32 anim_tick) noexcept {
    constexpr u32 kWalkAnimRate = 6u;
    constexpr u32 kRunAnimRate = 3u;
    constexpr u32 kWalkPhaseMask = 3u;
    constexpr u32 kRunModeMin = 2u;
    constexpr usize kBackSpriteCount = kPartySpriteSlotCount * 3u;
    constexpr std::array<usize, 4> kWalkPhaseOffsets{0u, kFieldSpriteStride, 0u, 2u * kFieldSpriteStride};
    constexpr std::array<usize, 4> kBackWalkOffsets{0u, kPartySpriteSlotCount, 0u, 2u * kPartySpriteSlotCount};
    constexpr std::array<usize, 4> kCompactWalkOffsets{0u, 1u, 0u, 2u};
    const u32 rate = (move_mode >= kRunModeMin) ? kRunAnimRate : kWalkAnimRate;
    const auto phase = static_cast<usize>((anim_tick / rate) & kWalkPhaseMask);
    if (form == CharacterForm::Whelp && content.sprites.size() > kWhelpFieldBaseSlot + 2u) {
        return kWhelpFieldBaseSlot + (move_mode != 0u ? kCompactWalkOffsets[phase] : 0u);
    }
    if (facing_away && base_slot < kPartySpriteSlotCount &&
        content.sprites.size() >= kBackFieldSpriteBase + kBackSpriteCount) {
        const usize back_idx = kBackFieldSpriteBase + base_slot + (move_mode != 0u ? kBackWalkOffsets[phase] : 0u);
        if (ValidImage(content.sprites[back_idx])) return back_idx;
    }
    const usize safe_slot = base_slot < content.sprites.size() ? base_slot : (base_slot % content.sprites.size());
    if (move_mode != 0u && content.sprites.size() > (2u * kFieldSpriteStride + base_slot)) {
        return base_slot + kWalkPhaseOffsets[phase];
    }
    return safe_slot;
}

[[nodiscard]] const sim::RenderImage* ResolvePartyActiveSprite(const sdk::HostServiceTable* services,
                                                               const GameContent* content, usize slot,
                                                               CharacterForm form, u32 move_mode, bool facing_away,
                                                               bool personal_anim, u32 anim_tick,
                                                               RenderScratch& scratch, u64& out_tex_id) {
    out_tex_id = 0u;
    if (content == nullptr) return nullptr;
    const u8 gen = ContentGenerationTag(content);
    if (personal_anim && (kBattleSpriteBase + slot) < content->party_animations.size()) {
        const usize anim_idx = kBattleSpriteBase + slot;
        const auto& clip = content->party_animations[anim_idx].attack;
        if (const sim::RenderImage* frame = clip.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
            out_tex_id = MakeAnimFrameTextureId(kAnimKindFieldParty, static_cast<u32>(anim_idx), kAnimClipAttack,
                                                static_cast<u16>(frame - clip.frames.data()), gen);
            UploadEnemyImageCached(services, scratch.uploaded_stamps, out_tex_id, *frame);
            return frame;
        }
    }
    if (!content->sprites.empty()) {
        const usize sprite_idx = ResolveFieldSpriteIndex(*content, slot, form, move_mode, facing_away, anim_tick);
        out_tex_id = kSpriteTexBaseId + sprite_idx;
        return (sprite_idx < content->sprites.size() && ValidImage(content->sprites[sprite_idx]))
                   ? &content->sprites[sprite_idx]
                   : nullptr;
    }
    if (!content->party_animations.empty()) {
        const usize anim_idx = (kBattleSpriteBase + slot < content->party_animations.size())
                                   ? (kBattleSpriteBase + slot)
                                   : (slot % content->party_animations.size());
        const auto& clip = content->party_animations[anim_idx].idle;
        if (const sim::RenderImage* frame = clip.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
            out_tex_id = MakeAnimFrameTextureId(kAnimKindFieldParty, static_cast<u32>(anim_idx), kAnimClipIdle,
                                                static_cast<u16>(frame - clip.frames.data()), gen);
            UploadEnemyImageCached(services, scratch.uploaded_stamps, out_tex_id, *frame);
            return frame;
        }
    }
    return nullptr;
}

void BuildPartySprites(const sdk::HostServiceTable* services, const GameContent* content,
                       const party::PartyRoster& roster, const FieldMap& area, const FieldScene& field_scene,
                       u32 anim_tick, f32 alpha, RenderScratch& scratch) {
    constexpr usize kRightOctantMin = 1u;
    constexpr usize kRightOctantMax = 3u;
    constexpr usize kAwayOctantLeft = 7u;
    const auto party = field_scene.controller.Party();
    const f32 clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
    const i32 cam_oct = ::core::math::RoundI32(field_scene.controller.Camera().YawRadians() / kFacingOctantRad);
    scratch.sprites.reserve(scratch.sprites.size() + party.size());
    scratch.draw_meta.reserve(scratch.draw_meta.size() + party.size());
    for (usize i = 0u; i < party.size(); ++i) {
        if (!party[i].active) continue;
        const auto rel_oct = static_cast<usize>((static_cast<i32>(party[i].facing & kFacingMask) - cam_oct) & 7);
        const bool facing_away = (rel_oct == 0u || rel_oct == 1u || rel_oct == kAwayOctantLeft);
        const usize slot = (i < roster.active_members.size()) ? ResolvePartySpriteSlot(roster, roster.active_members[i])
                                                              : ResolvePartySpriteSlotFromForm(party[i].form);
        const u32 move_mode = std::max<u32>(
            party[i].mode, i < field_scene.party_move_mode.size() ? u32{field_scene.party_move_mode[i]} : 0u);
        u64 tex_id = 0u;
        const sim::RenderImage* active_img = ResolvePartyActiveSprite(
            services, content, slot, party[i].form, move_mode, facing_away,
            i == 0u && field_scene.controller.IsPersonalActionActive(), anim_tick, scratch, tex_id);
        Vec3 pos = party[i].position;
        if (i < field_scene.prev_party_pos.size() && i < field_scene.curr_party_pos.size()) {
            const Vec3& prev = field_scene.prev_party_pos[i];
            const Vec3& curr = field_scene.curr_party_pos[i];
            pos = Vec3{prev.x + (curr.x - prev.x) * clamped_alpha, prev.y + (curr.y - prev.y) * clamped_alpha,
                       prev.z + (curr.z - prev.z) * clamped_alpha};
        }
        const f32 ground_y =
            area.corner_heights.empty() ? pos.y : SampleVisualTerrainHeight(area, scratch, {pos.x, pos.z});
        const f32 finite_ground_y = std::isfinite(ground_y) ? ground_y : 0.0f;
        const f32 y = std::isfinite(pos.y) ? std::max(pos.y, finite_ground_y) : finite_ground_y;
        const bool flip_x = (rel_oct >= kRightOctantMin && rel_oct <= kRightOctantMax);
        scratch.sprites.push_back(sdk::SpriteDraw{{pos.x, y, pos.z},
                                                  ComputeSpriteWorldSize(active_img, 1.0f, kPartySpriteHeight),
                                                  {0.5f, 1.0f},
                                                  {0.0f, 0.0f},
                                                  {1.0f, 1.0f},
                                                  kWhiteColor,
                                                  tex_id,
                                                  0u,
                                                  kSpriteLayer,
                                                  sdk::kBlendAlpha,
                                                  true,
                                                  flip_x,
                                                  true,
                                                  false,
                                                  false});
        const u64 base_tex_id = tex_id != 0u ? tex_id : (kSpriteTexBaseId + slot);
        const u64 draw_id = (base_tex_id >> kFieldPartyDrawIdShift) != 0u
                                ? base_tex_id
                                : ((u64{i + 1u} << kFieldPartyDrawIdShift) | (base_tex_id & kDrawIdLow48Mask));
        scratch.draw_meta.push_back(MakeActorDrawMeta(draw_id, finite_ground_y));
    }
}

[[nodiscard]] const NpcRuntimeState* FindNpcStateForPlacement(const FieldScene& field_scene, const Placement& p,
                                                              usize placement_index) noexcept {
    if (placement_index < field_scene.placement_to_npc_state.size()) {
        const u32 npc_idx = field_scene.placement_to_npc_state[placement_index];
        if (npc_idx == NpcRuntimeState::kInvalidPlacementIndex) return nullptr;
        if (npc_idx < field_scene.npc_states.size() && field_scene.npc_states[npc_idx].placement_id == p.id) {
            return &field_scene.npc_states[npc_idx];
        }
    }
    for (const auto& st : field_scene.npc_states) {
        if (st.placement_id == p.id) return &st;
    }
    return nullptr;
}

void ResolvePlacementPose(const Placement& p, const NpcRuntimeState* st, f32 alpha, Vec2& out_pos,
                          bool& out_flip) noexcept {
    out_pos = p.position;
    out_flip = p.facing_left;
    if (st == nullptr) return;
    const f32 clamped_alpha = std::clamp(alpha, 0.0f, 1.0f);
    out_pos = Vec2{st->prev_position.x + (st->position.x - st->prev_position.x) * clamped_alpha,
                   st->prev_position.y + (st->position.y - st->prev_position.y) * clamped_alpha};
    out_flip = st->facing_left;
}

[[nodiscard]] u16 ParseAreaNumericId(StrView area_id, u32 fallback_index) noexcept {
    constexpr u32 kDecimalRadix = 10u;
    u32 parsed = 0u;
    bool has_digit = false;
    for (const char ch : area_id) {
        if (ch >= '0' && ch <= '9') {
            parsed = parsed * kDecimalRadix + static_cast<u32>(ch - '0');
            has_digit = true;
        }
    }
    return static_cast<u16>(has_digit ? parsed : fallback_index);
}

void BuildPlacementSprites(const sdk::HostServiceTable* services, const FieldMap& area, u32 area_index,
                           const FieldStory& story, const bof3::core::FlagBank& flags, const FieldScene* field_scene,
                           u32 anim_tick, f32 alpha, RenderScratch& scratch) {
    const u8 area_gen = AreaGenerationTag(area, area_index);
    const u16 area_num = ParseAreaNumericId(area.area_id, area_index);
    scratch.sprites.reserve(scratch.sprites.size() + area.placements.size());
    scratch.draw_meta.reserve(scratch.draw_meta.size() + area.placements.size());
    for (usize idx = 0u; idx < area.placements.size(); ++idx) {
        const auto& p = area.placements[idx];
        if (p.model_index.has_value() || !p.Active(story, area)) continue;
        const NpcRuntimeState* npc_state =
            field_scene != nullptr ? FindNpcStateForPlacement(*field_scene, p, idx) : nullptr;
        if (npc_state != nullptr && npc_state->script_state.hidden) continue;
        Vec2 ppos{};
        bool pflip = true;
        ResolvePlacementPose(p, npc_state, alpha, ppos, pflip);

        const sim::RenderImage* active_img = &p.image;
        const u32 packed_sprite = (area_index << kAreaModelTexShift) | (p.id & kPlacementIdLowMask);
        u64 tid = kPlacementTexBaseId + (u64{area_index} << kAreaModelTexShift) + p.id;
        if (p.kind == PlacementKind::Chest && IsChestOpened(flags, static_cast<u16>(area_index), p.id) &&
            ValidImage(p.opened)) {
            active_img = &p.opened;
            tid = MakeAnimFrameTextureId(kAnimKindPlacement, packed_sprite, kAnimClipOpened, 0u, area_gen);
            UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *active_img);
        } else if (p.motion.Duration() > 0u) {
            if (const sim::RenderImage* frame = p.motion.Sample(anim_tick); frame != nullptr && ValidImage(*frame)) {
                active_img = frame;
                tid = MakeAnimFrameTextureId(kAnimKindPlacement, packed_sprite, kAnimClipIdle,
                                             static_cast<u16>(frame - p.motion.frames.data()), area_gen);
                UploadEnemyImageCached(services, scratch.uploaded_stamps, tid, *active_img);
            }
        }
        if (!ValidImage(*active_img)) continue;
        const f32 ground_y = SampleVisualTerrainHeight(area, scratch, ppos);
        const f32 finite_ground_y = std::isfinite(ground_y) ? ground_y : 0.0f;
        scratch.sprites.push_back(sdk::SpriteDraw{{ppos.x, finite_ground_y, ppos.y},
                                                  ComputeSpriteWorldSize(active_img, 1.0f, kPlacementSpriteHeight),
                                                  {0.5f, 1.0f},
                                                  {0.0f, 0.0f},
                                                  {1.0f, 1.0f},
                                                  kWhiteColor,
                                                  tid,
                                                  0u,
                                                  kSpriteLayer,
                                                  sdk::kBlendAlpha,
                                                  true,
                                                  pflip,
                                                  true,
                                                  false,
                                                  false});
        const bool is_interior = extras::ResolveAreaLightZone(area_num, ppos) == extras::AreaLightZone::Indoor;
        const bool is_staged = extras::IsWidescreenStagedCornerPlacement(area_num, ppos, area.width, area.height,
                                                                         is_interior, !p.script_program.empty());
        const u8 extra_flags = is_staged ? static_cast<u8>(ENGINE_DRAW_META_FLAG_WIDESCREEN_STAGED) : 0u;
        scratch.draw_meta.push_back(MakeActorDrawMeta(tid, finite_ground_y, extra_flags));
    }
}

} // namespace

void BuildFieldSprites(const sdk::HostServiceTable* services, const GameContent* content,
                       const party::PartyRoster& roster, const FieldMap& area, u32 area_index, const FieldStory& story,
                       const bof3::core::FlagBank& flags, const FieldScene* field_scene, bool hide_field_actors,
                       u32 anim_tick, f32 alpha, RenderScratch& scratch) {
    if (hide_field_actors) return;
    if (field_scene != nullptr) {
        BuildPartySprites(services, content, roster, area, *field_scene, anim_tick, alpha, scratch);
    }
    BuildPlacementSprites(services, area, area_index, story, flags, field_scene, anim_tick, alpha, scratch);
}

usize ResolvePartySpriteSlot(const CharacterIdentity& id) noexcept {
    usize len = 0u;
    while (len < id.name.size() && id.name[len] != '\0') ++len;
    const StrView name{id.name.data(), len};
    constexpr std::array<std::pair<StrView, usize>, kPartySpriteSlotCount> kSlotNames{{
        {"Ryu", 0u},
        {"Nina", 1u},
        {"Rei", 2u},
        {"Teepo", 3u},
        {"Momo", 4u},
        {"Peco", 5u},
        {"Garr", 6u},
    }};
    for (const auto& [canonical, slot] : kSlotNames) {
        if (name == canonical) return slot;
    }
    return static_cast<usize>(id.character_id % kPartySpriteSlotCount);
}

usize ResolvePartySpriteSlot(const party::PartyRoster& roster, CharacterId id) noexcept {
    const auto* ch = roster.Find(id);
    return ch != nullptr ? ResolvePartySpriteSlot(ch->identity) : 0u;
}

usize ResolvePartySpriteSlot(const battle::BattleRoster& roster, BattlerId id) noexcept {
    const auto* actor = roster.Find(id);
    return actor != nullptr ? ResolvePartySpriteSlot(actor->identity) : 0u;
}

usize ResolvePartySpriteSlotFromForm(CharacterForm form) noexcept {
    constexpr usize kSlotRyu = 0u;
    constexpr usize kSlotNina = 1u;
    constexpr usize kSlotRei = 2u;
    constexpr usize kSlotTeepo = 3u;
    constexpr usize kSlotMomo = 4u;
    constexpr usize kSlotPeco = 5u;
    constexpr usize kSlotGarr = 6u;
    switch (form) {
    case CharacterForm::NinaChild:
    case CharacterForm::NinaAdult:
        return kSlotNina;
    case CharacterForm::Rei:
        return kSlotRei;
    case CharacterForm::Teepo:
        return kSlotTeepo;
    case CharacterForm::Momo:
        return kSlotMomo;
    case CharacterForm::Peco:
        return kSlotPeco;
    case CharacterForm::Garr:
        return kSlotGarr;
    case CharacterForm::RyuChild:
    case CharacterForm::RyuAdult:
    case CharacterForm::Whelp:
    case CharacterForm::None:
        return kSlotRyu;
    }
    return kSlotRyu;
}

} // namespace bof3::scene
