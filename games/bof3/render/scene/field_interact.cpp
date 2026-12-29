#include "host_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bof3::scene {
namespace {

constexpr u32 kChestFlagBase = 512u;
constexpr u32 kGeneFlagBase = 1024u;
constexpr u32 kGeneSlotMask = 31u;
constexpr u32 kMinInnCost = 10u;
constexpr u32 kByteMask = 0xFFu;
constexpr u16 kDefaultWorldAreaId = 16u;
constexpr u16 kFairyVillageAreaFirst = 175u;
constexpr u16 kFairyVillageAreaLast = 185u;
constexpr f32 kMaxInteractDistSq = 4.0f;
constexpr f32 kCloseInteractDistSq = 0.75f;
constexpr f32 kInteractFacingDotMin = 0.15f;
constexpr f32 kWarpTriggerDistSq = 0.64f;
constexpr f32 kFadeRatePerSec = 3.0f;
constexpr std::array<Vec2, 8u> kFacingDirs{{
    {-0.7071f, -0.7071f},
    {0.0f, -1.0f},
    {0.7071f, -0.7071f},
    {1.0f, 0.0f},
    {0.7071f, 0.7071f},
    {0.0f, 1.0f},
    {-0.7071f, 0.7071f},
    {-1.0f, 0.0f},
}};

[[nodiscard]] bool IsSaveStatueMessage(StrView text) noexcept {
    return text.find("Record") != StrView::npos || text.find("record") != StrView::npos ||
           text.find("Save") != StrView::npos || text.find("Dragon Statue") != StrView::npos;
}

[[nodiscard]] bool WithinInteractCone(Vec3 leader_pos, u8 facing, Vec2 target_pos, f32& out_dist_sq) noexcept {
    const f32 dx = target_pos.x - leader_pos.x;
    const f32 dz = target_pos.y - leader_pos.z;
    out_dist_sq = dx * dx + dz * dz;
    if (out_dist_sq > kMaxInteractDistSq) return false;
    if (out_dist_sq <= kCloseInteractDistSq) return true;
    const f32 inv_len = 1.0f / std::sqrt(out_dist_sq);
    const Vec2 dir = kFacingDirs[facing & 7u];
    const f32 dot = (dx * inv_len) * dir.x + (dz * inv_len) * dir.y;
    return dot >= kInteractFacingDotMin;
}

[[nodiscard]] const Placement* FindBestInteractTarget(const FieldScene& field, const FieldMap& area,
                                                      const FieldStory& story, Vec3 leader_pos, u8 facing) noexcept {
    const Placement* best = nullptr;
    f32 best_d2 = kMaxInteractDistSq;
    for (usize index = 0; index < area.placements.size(); ++index) {
        const auto& p = area.placements[index];
        if (!p.Active(story, area)) continue;
        if (p.kind == PlacementKind::Entrance || p.kind == PlacementKind::Decoration) continue;
        f32 d2 = 0.0f;
        Vec2 position = p.position;
        if (index < field.placement_to_npc_state.size()) {
            const auto npc = field.placement_to_npc_state[index];
            if (npc < field.npc_states.size()) {
                const auto& actor = field.npc_states[npc];
                if (actor.script_state.hidden) continue;
                position = actor.position;
            }
        }
        if (WithinInteractCone(leader_pos, facing, position, d2) && d2 < best_d2) {
            best_d2 = d2;
            best = &p;
        }
    }
    return best;
}

[[nodiscard]] const Item* FindItemById(const GameContent* content, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const auto& it : content->items) {
        if (it.id == item_id) return &it;
    }
    return nullptr;
}

void OpenPlacementDialogue(FieldScene& field, const FieldMap& area, const Placement& best, const Str& hero_name) {
    const StrView raw = area.messages[*best.message_index];
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.message_index = *best.message_index;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = raw;
    if (*best.message_index < area.message_choices.size()) {
        req.choices = area.message_choices[*best.message_index];
    }
    if (IsSaveStatueMessage(raw)) {
        if (req.choices.empty()) req.choices = {"Yes", "No"};
        field.pending_dialogue_action = FieldDialogueAction::SaveStatue;
        field.pending_dialogue_param = best.value > 0u ? best.value : 1u;
    } else if (!req.choices.empty()) {
        field.pending_dialogue_action = FieldDialogueAction::StoryChoice;
    }
    field.dialogue_box.Open(req, {.hero_name = hero_name});
}

void StepNpcFacingForInteract(FieldScene& field, u32 placement_id, f32 leader_x) noexcept {
    for (auto& st : field.npc_states) {
        if (st.placement_id == placement_id) {
            st.facing_left = (leader_x < st.position.x);
            return;
        }
    }
}

[[nodiscard]] ::core::StrID FindBerryItemKey(const GameContent* content) {
    if (content != nullptr) {
        for (const auto& it : content->items) {
            if (it.name.find("Berr") != Str::npos || it.name.find("Apple") != Str::npos) {
                return ::core::StrID(std::format("item.{}.{}", it.category, it.id));
            }
        }
    }
    return ::core::StrID("item.0.1");
}

} // namespace

void OpenSimpleDialogue(FieldScene& field, const Str& hero_name, StrView text) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = text;
    field.dialogue_box.Open(req, {.hero_name = hero_name});
}

void SceneHost::InteractWithChest(FieldScene& field, const Placement& chest) {
    PlaySfxCue(sfx::kChest);
    extras::OnChestOpenedAchievement(m_achievements, m_tick_count);
    if (const Item* item = FindItemById(m_content, chest.value); item != nullptr) {
        const ::core::StrID stack_key(std::format("item.{}.{}", item->category, item->id));
        (void)party::AddStack(m_inventory, stack_key, 1);
        OpenSimpleDialogue(field, m_hero_name, "Obtained " + item->name + "!");
        return;
    }
    const u32 zenny = chest.value > 0u ? chest.value : 50u;
    m_inventory.currency += static_cast<i64>(zenny);
    OpenSimpleDialogue(field, m_hero_name, "Found " + std::to_string(zenny) + " Zenny!");
}

bool SceneHost::TryFieldInteract(FieldScene& field, const FieldMap& area) {
    const Vec3 lp = field.controller.Leader().position;
    const Placement* best = FindBestInteractTarget(field, area, m_story, lp, field.controller.Leader().facing);
    if (best == nullptr) {
        if (field.area_id < kFairyVillageAreaFirst || field.area_id > kFairyVillageAreaLast) return false;
        EnterFairyVillage();
        return true;
    }

    if (IsDevRoomArea(field.area_id)) {
        StepNpcFacingForInteract(field, best->id, lp.x);
        return HandleDevRoomInteract(field, *best);
    }

    if (best->kind == PlacementKind::Chest) {
        const u32 flag_bit = kChestFlagBase + (u32{field.area_id} * 32u + (best->id & 31u));
        if (m_flags.Test(flag_bit)) return false;
        m_flags.Set(flag_bit);
        InteractWithChest(field, *best);
        return true;
    }
    if (best->kind == PlacementKind::Shop && m_content != nullptr) {
        EnterShop(best->value, *m_content);
        return true;
    }
    if (best->kind == PlacementKind::Inn) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, best->value)});
        return true;
    }
    if (best->kind == PlacementKind::Gene) {
        m_flags.Set(kGeneFlagBase + (best->value & kGeneSlotMask));
        PlaySfxCue(sfx::kChest);
        OpenSimpleDialogue(field, m_hero_name, "Discovered a Dragon Gene!");
        return true;
    }
    if (!best->script_program.empty()) {
        for (auto& st : field.npc_states) {
            if (st.placement_id == best->id) {
                auto& actor = st.script_state;
                actor.ended = false;
                actor.pc = actor.wait_ticks = actor.loop_count = actor.var_wait_ticks = 0u;
                actor.velocity = Vec3{0.0f};
                actor.moving = false;
                st.script_state.script_active = true;
                break;
            }
        }
        StepFieldActorScripts(field, area);
        if (m_fade.active || field.dialogue_box.Active() || !best->message_index.has_value()) return true;
    }
    if (!best->message_index.has_value() || *best->message_index >= area.messages.size() ||
        area.messages[*best->message_index].empty()) {
        return false;
    }
    StepNpcFacingForInteract(field, best->id, lp.x);
    OpenPlacementDialogue(field, area, *best, m_hero_name);
    return true;
}

void SceneHost::CheckFieldPortalsAndMusic(FieldScene& field, const FieldMap& area) {
    const Vec3 lp = field.controller.Leader().position;
    if (const MusicZone* mz = area.Zone({lp.x, lp.z}); mz != nullptr) {
        const u32 track = mz->Track(m_story, m_chapter);
        if (track != field.active_music_zone_track) {
            field.active_music_zone_track = track;
            PlayAreaMusic(area, {lp.x, lp.z});
        }
    }
    ApplyZoneEncounterRate(field, area, {lp.x, lp.z});
    if (m_fade.active) return;
    for (const auto& p : area.placements) {
        if (p.kind != PlacementKind::Warp || !p.Active(m_story, area)) continue;
        const f32 dx = p.position.x - lp.x;
        const f32 dz = p.position.y - lp.z;
        if (dx * dx + dz * dz <= kWarpTriggerDistSq) {
            PlaySfxCue(sfx::kPortal);
            if (p.return_to_previous) {
                if (m_return_location.valid && world::IsWorldMapArea(m_return_location.area_id)) {
                    BeginFieldWarpFade(m_return_location.area_id, "world", m_return_location.position, true);
                } else {
                    BeginFieldWarpFade(kDefaultWorldAreaId, "world", {}, true);
                }
            } else {
                const u16 dst = static_cast<u16>(p.value);
                BeginFieldWarpFade(dst, std::format("area{:03d}", dst), Vec3{p.destination.x, 0.0f, p.destination.y},
                                   false);
            }
            return;
        }
    }
}

void SceneHost::StepFadeTick(f64 fixed_dt) {
    if (!m_fade.active) return;
    const f32 delta = static_cast<f32>(fixed_dt) * kFadeRatePerSec;
    if (m_fade.fading_out) {
        m_fade.alpha = std::min(1.0f, m_fade.alpha + delta);
        if (m_fade.alpha >= 1.0f) {
            m_fade.fading_out = false;
            if (m_fade.fade_only) {
                m_fade.active = false;
                m_fade.fade_only = false;
                m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
                return;
            }
            if (m_fade.to_world_map) {
                if (EnterWorldMap(m_fade.target_area, nullptr, nullptr, static_cast<u16>(m_current_area_index)) &&
                    m_fade.target_pos) {
                    const auto pos = *m_fade.target_pos;
                    if (auto* world = std::get_if<WorldMapScene>(&m_scene))
                        world->controller.SetPosition({pos.x, pos.z});
                }
            } else {
                EnterField(m_fade.target_area, m_fade.target_slug, m_fade.target_pos);
            }
            m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
        }
    } else {
        m_fade.alpha = std::max(0.0f, m_fade.alpha - delta);
        if (m_fade.alpha <= 0.0f) {
            m_fade.active = false;
            m_fade.fade_only = false;
            m_game_clock.SetMode(bof3::core::TickMode::Gameplay30Hz);
        }
    }
}

void SceneHost::StepFieldDialogue(FieldScene& field, u32 repeated, u32 pressed, f64 fixed_dt) {
    EmitMenuNavigationSfx(*this, repeated, pressed);
    dialogue::BoxConfig cfg = field.dialogue_box.Config();
    cfg.message_speed = m_message_speed;
    field.dialogue_box.SetConfig(cfg);
    (void)field.dialogue_box.Tick(fixed_dt, repeated, pressed);
    if (field.dialogue_box.Active()) return;

    const i32 choice = field.dialogue_box.LastChoice();
    field.last_dialogue_choice = choice;
    const auto action = field.pending_dialogue_action;
    const u32 param = field.pending_dialogue_param;
    field.pending_dialogue_action = FieldDialogueAction::None;
    field.pending_dialogue_param = 0u;
    if (action == FieldDialogueAction::SaveStatue && choice == 0) {
        (void)SaveToSlot(std::clamp<u32>(param, 1u, static_cast<u32>(save::kPs1MemCardSlotCount)));
        OpenSimpleDialogue(field, m_hero_name, "Recorded your adventure.");
    } else if (action == FieldDialogueAction::InnConfirm && choice == 0) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, param)});
    } else if (action == FieldDialogueAction::StoryChoice && choice >= 0) {
        m_scenario_state.script_vars[0] = static_cast<u8>(static_cast<u32>(choice) & kByteMask);
    } else if (action == FieldDialogueAction::DevRoomExitConfirm && choice == 0) {
        ExitDevRoom();
    }
}

void ApplyPersonalActionHits(SceneHost& host, FieldScene& field, const FieldMap& area,
                             Span<const field::PersonalActionHitResult> hits) {
    constexpr f32 kHitMatchDistSq = 2.5f;
    for (const auto& hit : hits) {
        if (hit.unlocked_chest) {
            for (const auto& p : area.placements) {
                if (p.kind != PlacementKind::Chest) continue;
                const f32 dx = p.position.x - hit.hit_cell.x;
                const f32 dz = p.position.y - hit.hit_cell.y;
                if ((dx * dx + dz * dz) > kHitMatchDistSq) continue;
                const u32 flag_bit = kChestFlagBase + (u32{field.area_id} * 32u + (p.id & 31u));
                if (!host.Flags().Test(flag_bit)) {
                    host.Flags().Set(flag_bit);
                    host.PlaySfxCue(sfx::kChest);
                    if (const Item* item = FindItemById(host.Content(), p.value); item != nullptr) {
                        const ::core::StrID key(std::format("item.{}.{}", item->category, item->id));
                        (void)party::AddStack(host.Inventory(), key, 1);
                        OpenSimpleDialogue(field, host.HeroName(), "Unlocked " + item->name + "!");
                    } else {
                        const u32 zenny = p.value > 0u ? p.value : 50u;
                        host.Inventory().currency += static_cast<i64>(zenny);
                        OpenSimpleDialogue(field, host.HeroName(), "Unlocked " + std::to_string(zenny) + " Zenny!");
                    }
                    break;
                }
            }
        }
        if (hit.forage_berries) {
            (void)party::AddStack(host.Inventory(), FindBerryItemKey(host.Content()), 1);
            host.PlaySfxCue(sfx::kChest);
            OpenSimpleDialogue(field, host.HeroName(), "Foraged Berries!");
        } else if (hit.forage_caterpillar) {
            host.PlaySfxCue(sfx::kCancel);
            OpenSimpleDialogue(field, host.HeroName(), "A caterpillar fell out!");
        }
        if (hit.bonus_coins > 0u) {
            host.Inventory().currency += static_cast<i64>(hit.bonus_coins);
            host.PlaySfxCue(sfx::kChest);
            OpenSimpleDialogue(field, host.HeroName(), std::format("Found {} Zenny!", hit.bonus_coins));
        }
        if (hit.pushed_rock) {
            const u8 facing = field.controller.Leader().facing;
            const Vec2 dir = kFacingDirs[facing & 7u];
            for (auto& st : field.npc_states) {
                const Placement* p = ResolvePlacement(area, st);
                if (p == nullptr || !p->blocks_walk) continue;
                const f32 dx = st.position.x - hit.hit_cell.x;
                const f32 dz = st.position.y - hit.hit_cell.y;
                if ((dx * dx + dz * dz) <= kHitMatchDistSq &&
                    field.controller.TryPushRock(area, st.position, facing, field.controller.Leader().height_fixed)) {
                    st.position.x += dir.x;
                    st.position.y += dir.y;
                    st.script_state.position.x = st.position.x;
                    st.script_state.position.z = st.position.y;
                    host.PlaySfxCue(sfx::kLeaderAction);
                    break;
                }
            }
        }
    }
}

} // namespace bof3::scene
