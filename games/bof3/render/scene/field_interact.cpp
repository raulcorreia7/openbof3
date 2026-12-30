#include <bof3/systems/party/party.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>
#include <bof3/systems/world/region_registry.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>

namespace bof3::scene {

[[nodiscard]] bool DrainAreaActions(SceneHost& host, FieldScene& field, const FieldMap& area,
                                    story::AreaScriptContext& actx, story::PsxPrimEmitter* emitter);
[[nodiscard]] u32 ResolveRetailChestFlagBit(u16 area_id, u32 placement_id) noexcept;
[[nodiscard]] bool GrantUnifiedDragonGene(SceneHost& host, FieldScene& field, u32 gene_index, Opt<u32> placement_id,
                                          bool show_dialogue);
void TriggerSaveBrowserOrFallback(SceneHost& host, FieldScene& field, u32 preferred_slot, u32 port_index);
[[nodiscard]] bool& ActorInteractDialogueAllowed() noexcept;

namespace {

using namespace ::core::literals;

// Retail chest/search-spot flag banks matching field_portals.cpp ApplyReward encoding,
// disjoint from StoryFlag (0x0001..0x1301) and canonical Dragon Gene flags (0x6000..0x6011).
constexpr u32 kRetailSearchSpotFlagBase = 0x4000u;
constexpr u32 kRetailActorChestFlagBase = 0x4100u;
constexpr u32 kRetailUnflaggedChestFlagBase = 0x4200u;
constexpr u32 kRetailActorChestIdOffset = 256u;
constexpr u32 kRetailUnflaggedChestIdMin = 512u;
constexpr u32 kRetailNoFlagSentinel = 255u;
constexpr u32 kRetailActorNoFlagSentinel = 511u;
constexpr u32 kChestFlagsPerArea = 32u;
constexpr u32 kChestSlotMask = 31u;
constexpr u32 kItemProtoCategoryShift = 32u;
constexpr u64 kItemProtoIdMask = 0xFFFF'FFFFULL;
constexpr u32 kVitalItemCategory = 4u;
constexpr u32 kFallbackZennyReward = 40u;

// Unified Dragon Gene bitbank (0x6000..0x6011), completely disjoint from StoryFlag::TowerEntered (0x0401).
constexpr u32 kCanonicalGeneFlagBase = 0x6000u;
constexpr u32 kLegacyDevRoomGeneFlagBase = 1024u;

// Personal action cleared-obstacle / unlocked-door / switch flag banks (0x6200..0x7FFF).
constexpr u32 kPersonalClearedFlagBase = 0x6200u;
constexpr u32 kPersonalSwitchFlagBase = 0x7000u;

constexpr u16 kTalkCategory2Bit = 0x8000u;
constexpr u16 kTalkRefMask = 0x0FFFu;
constexpr u32 kMinInnCost = 10u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kBitsPerWord = 64u;
constexpr u32 kMaxStoryChapterBank = 19u;
constexpr u32 kMaxLocalFlagBit = 64u;
constexpr u32 kGroupArea = 1u;
constexpr u32 kGroupEventFlag = 12u;
constexpr u32 kGroupVitalItem = 13u;
constexpr u32 kGroupPartyFlag = 15u;
constexpr u32 kGroupGeneFound = 16u;
constexpr u16 kDefaultWorldAreaId = 16u;
constexpr u16 kFairyVillageAreaFirst = 175u;
constexpr u16 kFairyVillageAreaLast = 185u;
constexpr f32 kMaxInteractDistSq = 4.0f;
constexpr f32 kCloseInteractDistSq = 0.75f;
constexpr f32 kInteractFacingDotMin = 0.15f;
constexpr f32 kFadeRatePerSec = 3.0f;
constexpr f32 kHitMatchDistSq = 2.5f;
constexpr StrView kSaveBrowserSceneId = "bof3.save_browser";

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

[[nodiscard]] Vec2 ClosestPointOnPlacement(Vec2 center, Vec2 half_extent, Vec2 query) noexcept {
    if (half_extent.x <= 0.0f && half_extent.y <= 0.0f) return center;
    const f32 hx = std::max(0.0f, half_extent.x);
    const f32 hz = std::max(0.0f, half_extent.y);
    return Vec2{std::clamp(query.x, center.x - hx, center.x + hx), std::clamp(query.y, center.y - hz, center.y + hz)};
}

[[nodiscard]] bool WithinInteractCone(Vec3 leader_pos, u8 facing, Vec2 target_pos, Vec2 half_extent,
                                      f32& out_dist_sq) noexcept {
    const Vec2 closest = ClosestPointOnPlacement(target_pos, half_extent, {leader_pos.x, leader_pos.z});
    const f32 dx = closest.x - leader_pos.x;
    const f32 dz = closest.y - leader_pos.z;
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
    for (usize index = 0u; index < area.placements.size(); ++index) {
        const auto& p = area.placements[index];
        if (!p.Active(story, area)) continue;
        if (p.kind == PlacementKind::Entrance || p.kind == PlacementKind::Decoration) continue;
        f32 d2 = 0.0f;
        Vec2 position = p.position;
        if (index < field.placement_to_npc_state.size()) {
            const u32 npc = field.placement_to_npc_state[index];
            if (npc < field.npc_states.size()) {
                const auto& actor = field.npc_states[npc];
                if (actor.script_state.hidden) continue;
                position = actor.position;
            }
        }
        if (WithinInteractCone(leader_pos, facing, position, p.half_extent, d2) && d2 < best_d2) {
            best_d2 = d2;
            best = &p;
        }
    }
    return best;
}

[[nodiscard]] const Item* FindItemByCategoryAndId(const GameContent* content, u32 category, u32 item_id) noexcept {
    if (content == nullptr || item_id == 0u) return nullptr;
    for (const auto& it : content->items) {
        if (it.category == category && it.id == item_id) return &it;
    }
    for (const auto& it : content->items) {
        if (it.id == item_id) return &it;
    }
    return nullptr;
}

void HideNpcForPlacement(FieldScene& field, u32 placement_id) noexcept {
    for (auto& st : field.npc_states) {
        if (st.placement_id == placement_id) {
            st.script_state.hidden = true;
            st.script_state.ended = true;
            return;
        }
    }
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
    return "item.0.1"_id;
}

[[nodiscard]] party::Character* FindRyuCharacter(party::PartyRoster& roster) noexcept {
    for (const CharacterId cid : roster.active_members) {
        if (auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == 0u) return ch;
    }
    for (const CharacterId cid : roster.reserve_members) {
        if (auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == 0u) return ch;
    }
    return roster.Find(roster.leader);
}

[[nodiscard]] const party::Character* FindRyuCharacterConst(const party::PartyRoster& roster) noexcept {
    for (const CharacterId cid : roster.active_members) {
        if (const auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == 0u) return ch;
    }
    for (const CharacterId cid : roster.reserve_members) {
        if (const auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == 0u) return ch;
    }
    return roster.Find(roster.leader);
}

[[nodiscard]] dialogue::DialogueTokens BuildDialogueTokens(const SceneHost& host, Opt<u32> gene_id = {},
                                                           StrView item_name = {}) {
    dialogue::DialogueTokens tokens{};
    tokens.hero_name = host.HeroName();
    const auto& roster = host.Roster();
    const CharacterId leader_id = !roster.active_members.empty() ? roster.active_members.front() : roster.leader;
    tokens.leader_name = roster.Contains(leader_id) ? MemberDisplayName(roster, leader_id) : host.HeroName();
    if (gene_id.has_value() && *gene_id < host.Dragons().Genes().size()) {
        tokens.gene_name = host.Dragons().Genes()[*gene_id].name;
    }
    if (!item_name.empty()) tokens.item_name = Str{item_name};
    tokens.zenny_text = std::to_string(host.Inventory().currency);
    return tokens;
}

[[nodiscard]] bool TryOpenChestPlacement(SceneHost& host, FieldScene& field, const Placement& chest,
                                         bool unlocked_by_rei) {
    const u32 flag_bit = ResolveRetailChestFlagBit(field.area_id, chest.id);
    if (host.Flags().Test(flag_bit)) return false;

    const StrView verb = unlocked_by_rei ? StrView{"Unlocked"} : StrView{"Obtained"};
    if (chest.item_proto_id != 0u) {
        const auto encoded_cat = static_cast<u32>(chest.item_proto_id >> kItemProtoCategoryShift);
        const u32 category = encoded_cat > 0u ? (encoded_cat - 1u) : 0u;
        const u32 item_id = static_cast<u32>(chest.item_proto_id & kItemProtoIdMask);
        const Item* item = FindItemByCategoryAndId(host.Content(), category, item_id);
        const ::core::StrID stack_key(std::format("item.{}.{}", category, item_id));
        const i64 qty = static_cast<i64>(std::max<u32>(1u, chest.value));
        const i64 added = party::AddStack(host.Inventory(), stack_key, qty);
        if (added <= 0) {
            host.PlaySfxCue(sfx::kCancel);
            OpenSimpleDialogue(field, host.HeroName(), "Can't carry any more.");
            return true;
        }
        if (category == kVitalItemCategory && !std::ranges::contains(host.Inventory().vital_items, item_id)) {
            host.Inventory().vital_items.push_back(item_id);
        }
        host.Flags().Set(flag_bit);
        host.PlaySfxCue(sfx::kChest);
        extras::OnChestOpenedAchievement(host.Achievements(), host.TickCount());
        if (chest.opened.width == 0u) HideNpcForPlacement(field, chest.id);
        const Str label = item != nullptr && !item->name.empty() ? item->name : std::format("Item #{}", item_id);
        const Str msg = qty > 1 ? std::format("{} {} x{}!", verb, label, qty) : std::format("{} {}!", verb, label);
        OpenSimpleDialogue(field, host.HeroName(), msg);
        return true;
    }

    // Retail currency chest or search spot (item_proto_id == 0u; value = id * 40 Zenny).
    host.Flags().Set(flag_bit);
    host.PlaySfxCue(sfx::kChest);
    extras::OnChestOpenedAchievement(host.Achievements(), host.TickCount());
    if (chest.opened.width == 0u) HideNpcForPlacement(field, chest.id);
    const u32 zenny = chest.value > 0u ? chest.value : kFallbackZennyReward;
    host.Inventory().currency += static_cast<i64>(zenny);
    const StrView money_verb = unlocked_by_rei ? StrView{"Unlocked"} : StrView{"Found"};
    OpenSimpleDialogue(field, host.HeroName(), std::format("{} {} Zenny!", money_verb, zenny));
    return true;
}

[[nodiscard]] bool DrainDialogueOpcodeEvents(SceneHost& host, FieldScene& field) {
    std::vector<dialogue::MessageOpcodeEvent> events{};
    field.dialogue_box.DrainOpcodeEvents(events);
    bool handled_save = false;
    for (const auto& ev : events) {
        switch (ev.kind) {
        case dialogue::MessageOpcodeKind::PlaySe:
            host.PlaySfxCue(static_cast<u16>(ev.param_a & 0xFFFFu));
            break;
        case dialogue::MessageOpcodeKind::OpenSaveBrowser:
            handled_save = true;
            TriggerSaveBrowserOrFallback(host, field, ev.param_a, ev.param_b);
            break;
        case dialogue::MessageOpcodeKind::OpenShop:
            if (host.Content() != nullptr) host.EnterShop(ev.param_a, *host.Content());
            break;
        case dialogue::MessageOpcodeKind::OpenInn:
            host.EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, ev.param_a)});
            break;
        case dialogue::MessageOpcodeKind::GrantGene:
            (void)GrantUnifiedDragonGene(host, field, ev.param_a, {}, false);
            break;
        case dialogue::MessageOpcodeKind::SetFlag:
            host.Flags().SetValue(ev.param_a, ev.param_b != 0u);
            break;
        case dialogue::MessageOpcodeKind::WarpArea: {
            const auto dst = static_cast<u16>(ev.param_a);
            const bool to_world = world::IsWorldMapArea(dst);
            const Str slug = to_world ? Str{"world"} : std::format("area{:03d}", dst);
            const u32 wx = (ev.param_b >> 16u) & 0xFFFFu;
            const u32 wz = ev.param_b & 0xFFFFu;
            const Opt<Vec3> pos = (wx != 0u || wz != 0u)
                                      ? Opt<Vec3>{Vec3{static_cast<f32>(wx), 0.0f, static_cast<f32>(wz)}}
                                      : Opt<Vec3>{};
            host.BeginFieldWarpFade(dst, slug, pos, to_world);
            return handled_save;
        }
        case dialogue::MessageOpcodeKind::None:
        case dialogue::MessageOpcodeKind::SetColor:
        case dialogue::MessageOpcodeKind::ResetColor:
        case dialogue::MessageOpcodeKind::SetBoxPlacement:
        case dialogue::MessageOpcodeKind::SetStyle:
        case dialogue::MessageOpcodeKind::ToggleInstant:
        case dialogue::MessageOpcodeKind::ToggleShake:
        case dialogue::MessageOpcodeKind::BoxEndDelay:
            break;
        }
    }
    return handled_save;
}

struct WorldReturnTarget {
    u16 area_id = kDefaultWorldAreaId;
    Opt<Vec3> spawn{};
};

[[nodiscard]] WorldReturnTarget ResolveReturnWorldMapArea(const GameContent* content, u16 from_area_id,
                                                          u32 scenario_id) noexcept {
    if (content != nullptr) {
        for (const auto& region : content->world_map.regions) {
            for (const auto& lm : region.landmarks) {
                if (lm.area == from_area_id && world::IsWorldMapArea(static_cast<u16>(region.area))) {
                    const Opt<Vec3> pos = (lm.position.x != 0.0f || lm.position.y != 0.0f)
                                              ? Opt<Vec3>{Vec3{lm.position.x, 0.0f, lm.position.y}}
                                              : Opt<Vec3>{};
                    return {.area_id = static_cast<u16>(region.area), .spawn = pos};
                }
            }
        }
    }
    // Retail 11-region fallback table matching region_registry.cpp (world00..world04).
    constexpr u16 kDesertStartArea = 152u;
    constexpr u16 kKombinatStartArea = 122u;
    constexpr u16 kOuterSeaStartArea = 116u;
    constexpr u16 kMaekyssStartArea = 105u;
    constexpr u16 kBlackShipStartArea = 98u;
    constexpr u16 kUrkanStartArea = 88u;
    constexpr u16 kAdultDaunaStartArea = 76u;
    constexpr u16 kRhapalaStartArea = 57u;
    constexpr u16 kWyndiaStartArea = 38u;
    constexpr u16 kWestWyndiaStartArea = 33u;
    constexpr u32 kDesertChapterId = 14u;
    u16 region_area = kDefaultWorldAreaId;
    if (from_area_id >= kDesertStartArea || scenario_id >= kDesertChapterId) {
        region_area = 152u;
    } else if (from_area_id >= kKombinatStartArea) {
        region_area = 151u;
    } else if (from_area_id >= kOuterSeaStartArea) {
        region_area = 121u;
    } else if (from_area_id >= kMaekyssStartArea) {
        region_area = 115u;
    } else if (from_area_id >= kBlackShipStartArea) {
        region_area = 104u;
    } else if (from_area_id >= kUrkanStartArea) {
        region_area = 88u;
    } else if (from_area_id >= kAdultDaunaStartArea) {
        region_area = 87u;
    } else if (from_area_id >= kRhapalaStartArea) {
        region_area = 65u;
    } else if (from_area_id >= kWyndiaStartArea) {
        region_area = 45u;
    } else if (from_area_id >= kWestWyndiaStartArea) {
        region_area = 33u;
    }
    if (const auto* spec = world::FindRegionalWorldByArea(region_area); spec != nullptr) {
        return {.area_id = spec->area_id, .spawn = Vec3{spec->default_spawn.x, 0.0f, spec->default_spawn.y}};
    }
    return {.area_id = region_area, .spawn = {}};
}

[[nodiscard]] const Placement* FindMatchingPlacementForHit(const FieldMap& area, const FieldScene& field,
                                                           const field::PersonalActionHitResult& hit,
                                                           Opt<PlacementKind> required_kind = {},
                                                           bool require_blocks_walk = false) noexcept {
    if (hit.hit_placement_id != 0u) {
        for (const auto& p : area.placements) {
            if (p.id != hit.hit_placement_id) continue;
            if (required_kind.has_value() && p.kind != *required_kind) break;
            if (require_blocks_walk && !p.blocks_walk) break;
            return &p;
        }
    }
    const Placement* best = nullptr;
    f32 best_d2 = kHitMatchDistSq;
    for (usize i = 0u; i < area.placements.size(); ++i) {
        const auto& p = area.placements[i];
        if (required_kind.has_value() && p.kind != *required_kind) continue;
        if (require_blocks_walk && !p.blocks_walk) continue;
        Vec2 pos = p.position;
        if (i < field.placement_to_npc_state.size()) {
            const u32 npc = field.placement_to_npc_state[i];
            if (npc < field.npc_states.size()) {
                if (field.npc_states[npc].script_state.hidden) continue;
                pos = field.npc_states[npc].position;
            }
        }
        const f32 dx = pos.x - hit.hit_cell.x;
        const f32 dz = pos.y - hit.hit_cell.y;
        const f32 d2 = dx * dx + dz * dz;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = &p;
        }
    }
    return best;
}

[[nodiscard]] bool TriggerPlacementScriptForPersonalHit(FieldScene& field, u32 placement_id) noexcept {
    for (auto& st : field.npc_states) {
        if (st.placement_id != placement_id) continue;
        st.script_state.ended = false;
        st.script_state.pc = 0u;
        st.script_state.wait_ticks = 0u;
        st.script_state.loop_count = 0u;
        st.script_state.var_wait_ticks = 0u;
        st.script_state.velocity = Vec3{0.0f};
        st.script_state.moving = false;
        st.script_state.script_active = true;
        return true;
    }
    return false;
}

[[nodiscard]] bool TryPushDynamicRockForHit(SceneHost& host, FieldScene& field, const FieldMap& area,
                                            const field::PersonalActionHitResult& hit) {
    const u8 facing = field.controller.Leader().facing;
    const Vec2 dir = kFacingDirs[facing & 7u];
    const auto try_push_state = [&](NpcRuntimeState& st) -> bool {
        if (st.script_state.hidden) return false;
        const Placement* p = ResolvePlacement(area, st);
        if (p == nullptr || !p->blocks_walk) return false;
        if (!field.controller.TryPushRock(area, st.position, facing, field.controller.Leader().height_fixed)) {
            return false;
        }
        st.position.x += dir.x;
        st.position.y += dir.y;
        st.script_state.position.x = st.position.x;
        st.script_state.position.z = st.position.y;
        host.PlaySfxCue(sfx::kLeaderAction);
        return true;
    };
    if (hit.hit_placement_id != 0u) {
        for (auto& st : field.npc_states) {
            if (st.placement_id == hit.hit_placement_id && try_push_state(st)) return true;
        }
    }
    for (auto& st : field.npc_states) {
        const f32 dx = st.position.x - hit.hit_cell.x;
        const f32 dz = st.position.y - hit.hit_cell.y;
        if ((dx * dx + dz * dz) <= kHitMatchDistSq && try_push_state(st)) return true;
    }
    return false;
}

} // namespace

u32 ResolveRetailChestFlagBit(u16 area_id, u32 placement_id) noexcept {
    if (placement_id < kRetailNoFlagSentinel) {
        return kRetailSearchSpotFlagBase + placement_id;
    }
    if (placement_id >= kRetailActorChestIdOffset && placement_id < kRetailActorNoFlagSentinel) {
        return kRetailActorChestFlagBase + (placement_id - kRetailActorChestIdOffset);
    }
    return kRetailUnflaggedChestFlagBase + (u32{area_id} * kChestFlagsPerArea + (placement_id & kChestSlotMask));
}

bool IsChestOpened(const bof3::core::FlagBank& flags, u16 area_id, u32 placement_id) noexcept {
    return flags.Test(ResolveRetailChestFlagBit(area_id, placement_id));
}

u32 ReadUnifiedFoundGenesMask(const SceneHost& host) noexcept {
    u32 mask = 0u;
    for (u32 g = 0u; g < script::kRetailDragonGeneCount; ++g) {
        if (host.Flags().Test(kCanonicalGeneFlagBase + g)) mask |= (1u << g);
    }
    // Compatibility bridge for Dev Room UnlockAllDevRoomDragonGenes (sets all 18 bits at 1024..1041).
    bool all_legacy_dev_bits = true;
    for (u32 g = 0u; g < script::kRetailDragonGeneCount; ++g) {
        if (!host.Flags().Test(kLegacyDevRoomGeneFlagBase + g)) {
            all_legacy_dev_bits = false;
            break;
        }
    }
    if (all_legacy_dev_bits) mask |= script::kRetailDragonGeneMask;

    if (const auto* ryu = FindRyuCharacterConst(host.Roster()); ryu != nullptr) {
        const auto genes = host.Dragons().Genes();
        const usize count = std::min<usize>(genes.size(), script::kRetailDragonGeneCount);
        for (usize g = 0u; g < count; ++g) {
            const bool by_bit = g < ryu->dragon_genes.gene_flags.size() && ryu->dragon_genes.gene_flags.Test(g);
            const ::core::StrID slug_id(genes[g].slug);
            const bool by_slug = std::ranges::contains(ryu->dragon_genes.unlocked_genes, slug_id);
            if (by_bit || by_slug) mask |= (1u << static_cast<u32>(g));
        }
    }
    return mask & script::kRetailDragonGeneMask;
}

void SyncUnifiedFoundGenesMask(SceneHost& host, u32 mask) {
    mask &= script::kRetailDragonGeneMask;
    auto* ryu = FindRyuCharacter(host.Roster());
    const auto genes = host.Dragons().Genes();
    if (ryu != nullptr && ryu->dragon_genes.gene_flags.size() < script::kRetailDragonGeneCount) {
        ryu->dragon_genes.gene_flags.resize(script::kRetailDragonGeneCount, false);
    }
    for (u32 g = 0u; g < script::kRetailDragonGeneCount; ++g) {
        const bool found = script::TestFoundGeneBit(mask, g);
        if (found) {
            host.Flags().Set(kCanonicalGeneFlagBase + g);
            if (ryu != nullptr) {
                ryu->dragon_genes.gene_flags.Set(g, true);
                if (g < genes.size()) {
                    (void)party::UnlockGene(*ryu, ::core::StrID{genes[g].slug});
                }
            }
        }
    }
}

bool GrantUnifiedDragonGene(SceneHost& host, FieldScene& field, u32 gene_index, Opt<u32> placement_id,
                            bool show_dialogue) {
    if (gene_index >= script::kRetailDragonGeneCount) return false;
    u32 mask = ReadUnifiedFoundGenesMask(host);
    if (script::TestFoundGeneBit(mask, gene_index)) {
        if (placement_id.has_value()) HideNpcForPlacement(field, *placement_id);
        return false;
    }
    mask = script::SetFoundGeneBit(mask, gene_index);
    SyncUnifiedFoundGenesMask(host, mask);
    if (placement_id.has_value()) HideNpcForPlacement(field, *placement_id);
    host.PlaySfxCue(sfx::kChest);
    if (show_dialogue) {
        const auto& def = host.Dragons().Gene(static_cast<party::GeneId>(gene_index));
        const Str label = !def.name.empty() ? def.name : Str{"Dragon"};
        dialogue::RetailMessageRequest req{};
        req.area_index = field.area_id;
        req.portrait_id = -1;
        req.raw_text = "Discovered the {gene} Gene!";
        field.dialogue_box.Open(req, BuildDialogueTokens(host, gene_index, label));
    }
    return true;
}

void TriggerSaveBrowserOrFallback(SceneHost& host, FieldScene& field, u32 preferred_slot, u32 port_index) {
    if (host.PushScene(kSaveBrowserSceneId)) return;
    const u32 slot =
        std::clamp<u32>(preferred_slot > 0u ? preferred_slot : 1u, 1u, static_cast<u32>(save::kPs1MemCardSlotCount));
    const auto port = port_index == 1u ? save::MemoryCardPort::Port2 : save::MemoryCardPort::Port1;
    if (host.SaveToSlot(slot, port)) {
        host.PlaySfxCue(sfx::kConfirm);
        OpenSimpleDialogue(field, host.HeroName(), std::format("Recorded your adventure to Slot {}.", slot));
    } else {
        host.PlaySfxCue(sfx::kCancel);
        OpenSimpleDialogue(field, host.HeroName(), "Cannot record here.");
    }
}

void OpenAreaMessageByIndex(SceneHost& host, FieldScene& field, const FieldMap& area, usize message_index,
                            u32 save_slot_hint) {
    if (message_index >= area.messages.size() || area.messages[message_index].empty()) return;
    const StrView raw = area.messages[message_index];
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.message_index = message_index;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = raw;
    if (message_index < area.message_choices.size()) {
        req.choices = area.message_choices[message_index];
    }
    if (IsSaveStatueMessage(raw)) {
        if (req.choices.empty()) req.choices = {"Yes", "No"};
        field.pending_dialogue_action = FieldDialogueAction::SaveStatue;
        field.pending_dialogue_param = save_slot_hint > 0u ? save_slot_hint : 1u;
    } else if (!req.choices.empty()) {
        field.pending_dialogue_action = FieldDialogueAction::StoryChoice;
    }
    field.dialogue_box.Open(req, BuildDialogueTokens(host));
}

void PopulateSetupStreamState(const SceneHost& host, const FieldScene& field, const FieldMap& area,
                              script::SetupStreamState& out_state) {
    out_state = {};
    out_state.scenario_id = static_cast<u8>(host.ActiveScenarioId() & kByteMask);
    out_state.scenario_state = host.ScenarioState().step;
    out_state.area_id = field.area_id;
    out_state.leader_id = static_cast<u8>(field.controller.Leader().form);
    out_state.script_vars = host.ScenarioState().script_vars;

    const Vec3 lp = field.controller.Leader().position;
    if (const MusicZone* mz = area.Zone({lp.x, lp.z}); mz != nullptr) {
        out_state.cell_type = static_cast<u8>(mz->room & kByteMask);
    } else if (area.width > 0u && area.height > 0u) {
        const i32 cx = ::core::math::FloorI32(lp.x);
        const i32 cz = ::core::math::FloorI32(lp.z);
        if (cx >= 0 && cz >= 0 && std::cmp_less(cx, area.width) && std::cmp_less(cz, area.height)) {
            const usize idx = static_cast<usize>(cz) * area.width + static_cast<usize>(cx);
            if (idx < area.cell_codes.size()) out_state.cell_type = area.cell_codes[idx];
        }
    }

    const u32 active_bank = host.ActiveScenarioId();
    for (u32 bit = 0u; bit < script::kSetupFlagTableSize; ++bit) {
        out_state.event_flags[bit] = host.Flags().Test(bit);
        out_state.scenario_flags[bit] = host.Flags().Test(bit);
        if (bit < kMaxLocalFlagBit) {
            out_state.scene_flags[bit] = host.Flags().Test((active_bank << 8u) | bit);
        }
    }

    for (const u32 vital_id : host.Inventory().vital_items) {
        if (vital_id < script::kSetupFlagTableSize) out_state.vital_items[vital_id] = true;
    }
    if (const GameContent* content = host.Content(); content != nullptr) {
        for (const auto& it : content->items) {
            if (it.category != kVitalItemCategory || it.id >= script::kSetupFlagTableSize) continue;
            const ::core::StrID key(std::format("item.{}.{}", it.category, it.id));
            if (party::StackCount(host.Inventory(), key) > 0) out_state.vital_items[it.id] = true;
        }
    }

    const auto& roster = host.Roster();
    const auto mark_party = [&](Span<const CharacterId> ids) {
        for (const CharacterId cid : ids) {
            const auto* ch = roster.Find(cid);
            if (ch != nullptr && ch->identity.joined && ch->identity.character_id < script::kSetupFlagTableSize) {
                out_state.party_flags[ch->identity.character_id] = true;
            }
        }
    };
    mark_party(roster.active_members);
    mark_party(roster.reserve_members);

    script::SyncFoundGenesMaskToSetupState(ReadUnifiedFoundGenesMask(host), out_state);
}

void SyncFieldStoryState(SceneHost& host, FieldStory& story, const FieldScene& field, const FieldMap& area) {
    const u32 chapter = host.ActiveScenarioId();
    const u32 found_genes = ReadUnifiedFoundGenesMask(host);
    if (found_genes != 0u) SyncUnifiedFoundGenesMask(host, found_genes);

    story.chapter = chapter;
    story.scenario = chapter;
    story.scene = host.ScenarioState().step;
    story.step = host.ScenarioState().step;
    story.leader = static_cast<u32>(field.controller.Leader().form);
    for (usize i = 0u; i < FieldStory::kScriptVarCount; ++i) {
        story.script_vars[i] = static_cast<i32>(host.ScenarioState().script_vars[i]);
    }

    const Vec3 lp = field.controller.Leader().position;
    if (const MusicZone* mz = area.Zone({lp.x, lp.z}); mz != nullptr) {
        story.room = mz->room;
    } else {
        story.room.reset();
    }

    story.conditions.clear();
    story.conditions.push_back(static_cast<u16>((kGroupArea << FieldStory::kGroupShift) | (field.area_id & kByteMask)));

    const Span<const u64> words = host.Flags().Words();
    for (usize word_idx = 0u; word_idx < words.size(); ++word_idx) {
        u64 bits = words[word_idx];
        while (bits != 0u) {
            const u32 bit = static_cast<u32>(std::countr_zero(bits));
            const u32 flag_id = static_cast<u32>(word_idx * kBitsPerWord + bit);
            bits &= (bits - 1u);

            if (flag_id < script::kSetupFlagTableSize) {
                story.conditions.push_back(static_cast<u16>((kGroupEventFlag << FieldStory::kGroupShift) | flag_id));
            }
            if (flag_id == FieldStory::kSpecialFlagKey) {
                story.conditions.push_back(FieldStory::kSpecialFlagKey);
            }
            const u32 bank = flag_id >> FieldStory::kGroupShift;
            const u32 local_bit = flag_id & FieldStory::kValueMask;
            if (bank <= kMaxStoryChapterBank && local_bit < kMaxLocalFlagBit) {
                story.conditions.push_back(FieldStory::LocalFlag(bank, local_bit));
            }
        }
    }

    for (const u32 vital_id : host.Inventory().vital_items) {
        if (vital_id <= kByteMask) {
            story.conditions.push_back(static_cast<u16>((kGroupVitalItem << FieldStory::kGroupShift) | vital_id));
        }
    }
    if (const GameContent* content = host.Content(); content != nullptr) {
        for (const auto& it : content->items) {
            if (it.category != kVitalItemCategory || it.id > kByteMask) continue;
            std::array<char, 32> buf{'i', 't', 'e', 'm', '.'};
            char* cur = buf.data() + 5u;
            const auto r1 = std::to_chars(cur, buf.data() + buf.size(), it.category);
            if (r1.ec != std::errc{} || r1.ptr >= buf.data() + buf.size() - 1u) continue;
            *r1.ptr = '.';
            const auto r2 = std::to_chars(r1.ptr + 1u, buf.data() + buf.size(), it.id);
            if (r2.ec != std::errc{}) continue;
            const ::core::StrID key(StrView{buf.data(), static_cast<usize>(r2.ptr - buf.data())});
            if (party::StackCount(host.Inventory(), key) > 0) {
                story.conditions.push_back(static_cast<u16>((kGroupVitalItem << FieldStory::kGroupShift) | it.id));
            }
        }
    }

    const auto& roster = host.Roster();
    const auto push_party = [&](Span<const CharacterId> ids) {
        for (const CharacterId cid : ids) {
            const auto* ch = roster.Find(cid);
            if (ch != nullptr && ch->identity.joined && ch->identity.character_id <= kByteMask) {
                story.conditions.push_back(
                    static_cast<u16>((kGroupPartyFlag << FieldStory::kGroupShift) | ch->identity.character_id));
            }
        }
    };
    push_party(roster.active_members);
    push_party(roster.reserve_members);

    for (u32 g = 0u; g < script::kRetailDragonGeneCount; ++g) {
        if (script::TestFoundGeneBit(found_genes, g)) {
            story.conditions.push_back(static_cast<u16>((kGroupGeneFound << FieldStory::kGroupShift) | g));
        }
    }

    std::ranges::sort(story.conditions);
    const auto dup = std::ranges::unique(story.conditions);
    story.conditions.erase(dup.begin(), dup.end());
}

void OpenSimpleDialogue(FieldScene& field, const Str& hero_name, StrView text) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = {};
    req.portrait_id = -1;
    req.raw_text = text;
    field.dialogue_box.Open(req, {.hero_name = hero_name, .leader_name = hero_name});
}

void SceneHost::InteractWithChest(FieldScene& field, const Placement& chest) {
    if (TryOpenChestPlacement(*this, field, chest, false)) {
        const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
        SyncFieldStoryState(*this, m_story, field, area);
    }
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
        const bool handled = HandleDevRoomInteract(field, *best);
        SyncFieldStoryState(*this, m_story, field, area);
        return handled;
    }

    if (best->kind == PlacementKind::Chest) {
        if (IsChestOpened(m_flags, field.area_id, best->id)) return false;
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
        const bool granted = GrantUnifiedDragonGene(*this, field, best->value, best->id, true);
        SyncFieldStoryState(*this, m_story, field, area);
        return granted;
    }
    if (best->talk_ref != Placement::kNoTalkRef && (best->talk_ref & kTalkCategory2Bit) != 0u) {
        const usize slot = static_cast<usize>(best->talk_ref & kTalkRefMask);
        if (slot < area.setup_lists.size() && !area.setup_lists[slot].empty()) {
            StepNpcFacingForInteract(field, best->id, lp.x);
            script::SetupStreamState setup_state{};
            PopulateSetupStreamState(*this, field, area, setup_state);
            const auto res = field.setup_vm.Execute(area.setup_lists[slot], setup_state);
            m_scenario_state.script_vars = setup_state.script_vars;
            field.setup_records_executed += res.records_executed;
            bool handled_talk = false;
            for (const auto& rec : res.decoded) {
                if (rec.kind != script::SetupRecordKind::EntityCallback) continue;
                if (rec.sets_message_id && rec.message_id < area.messages.size()) {
                    OpenAreaMessageByIndex(*this, field, area, rec.message_id, best->value);
                    handled_talk = true;
                    break;
                }
                if (rec.sets_callback) {
                    m_story_audio->area_ctx.actions.clear();
                    (void)DispatchAreaScript(rec.callback_index);
                    (void)DrainAreaActions(*this, field, area, m_story_audio->area_ctx,
                                           &m_render_subhost->scratch.emitter);
                    handled_talk = true;
                    break;
                }
            }
            SyncFieldStoryState(*this, m_story, field, area);
            if (handled_talk || m_fade.active || field.dialogue_box.Active()) return true;
        }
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
        bool& allow_talk = ActorInteractDialogueAllowed();
        const bool prev_allow = allow_talk;
        allow_talk = true;
        StepFieldActorScripts(field, area);
        allow_talk = prev_allow;
        if (m_fade.active || field.dialogue_box.Active() || !best->message_index.has_value()) return true;
    }
    if (!best->message_index.has_value() || *best->message_index >= area.messages.size() ||
        area.messages[*best->message_index].empty()) {
        return false;
    }
    StepNpcFacingForInteract(field, best->id, lp.x);
    OpenAreaMessageByIndex(*this, field, area, *best->message_index, best->value);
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
        if (p.blocks_walk && !m_flags.Test(kPersonalClearedFlagBase + u32{field.area_id} * 32u + (p.id & 31u))) {
            continue;
        }
        if (!field::FieldController::IsPointInWarpTrigger({lp.x, lp.z}, p)) continue;

        PlaySfxCue(sfx::kPortal);
        if (p.return_to_previous) {
            if (m_return_location.valid) {
                if (world::IsWorldMapArea(m_return_location.area_id)) {
                    BeginFieldWarpFade(m_return_location.area_id, "world", m_return_location.position, true);
                } else {
                    BeginFieldWarpFade(m_return_location.area_id, m_return_location.area_slug,
                                       m_return_location.position, false);
                }
            } else {
                const auto target = ResolveReturnWorldMapArea(m_content, field.area_id, m_active_scenario_id);
                BeginFieldWarpFade(target.area_id, "world", target.spawn, true);
            }
        } else {
            const auto dst = static_cast<u16>(p.value);
            const bool to_world = world::IsWorldMapArea(dst);
            const Str slug = to_world ? Str{"world"} : std::format("area{:03d}", dst);
            const Opt<Vec3> dest = (p.destination.x != 0.0f || p.destination.y != 0.0f)
                                       ? Opt<Vec3>{Vec3{p.destination.x, 0.0f, p.destination.y}}
                                       : Opt<Vec3>{};
            BeginFieldWarpFade(dst, slug, dest, to_world);
        }
        return;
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
    const bool handled_save_opcode = DrainDialogueOpcodeEvents(*this, field);
    if (!std::holds_alternative<FieldScene>(m_scene) || m_fade.active) return;
    if (field.dialogue_box.Active()) return;

    const i32 choice = field.dialogue_box.LastChoice();
    field.last_dialogue_choice = choice;
    const auto action = field.pending_dialogue_action;
    const u32 param = field.pending_dialogue_param;
    field.pending_dialogue_action = FieldDialogueAction::None;
    field.pending_dialogue_param = 0u;
    if (action == FieldDialogueAction::SaveStatue && choice == 0 && !handled_save_opcode) {
        TriggerSaveBrowserOrFallback(*this, field, param, 0u);
    } else if (action == FieldDialogueAction::InnConfirm && choice == 0) {
        EnterInn(menu::InnOffer{.base_cost = std::max<u32>(kMinInnCost, param)});
    } else if (action == FieldDialogueAction::StoryChoice && choice >= 0) {
        m_scenario_state.script_vars[0] = static_cast<u8>(static_cast<u32>(choice) & kByteMask);
    } else if (action == FieldDialogueAction::DevRoomExitConfirm && choice == 0) {
        ExitDevRoom();
    }
    if (std::holds_alternative<FieldScene>(m_scene)) {
        const FieldMap& area = m_current_area != nullptr ? *m_current_area : m_fallback_area;
        SyncFieldStoryState(*this, m_story, field, area);
    }
}

void ApplyPersonalActionHits(SceneHost& host, FieldScene& field, const FieldMap& area,
                             Span<const field::PersonalActionHitResult> hits) {
    const auto mark_switch = [&](const field::PersonalActionHitResult& hit, StrView toast) {
        const u32 bit = kPersonalSwitchFlagBase + (u32{field.area_id} * 32u + (hit.hit_placement_id & 31u));
        const bool next_val = !host.Flags().Test(bit);
        host.Flags().SetValue(bit, next_val);
        host.PlaySfxCue(sfx::kConfirm);
        if (!toast.empty()) host.ShowToast(toast);
        if (hit.hit_placement_id != 0u) (void)TriggerPlacementScriptForPersonalHit(field, hit.hit_placement_id);
    };

    const auto clear_destructible = [&](const field::PersonalActionHitResult& hit, u16 sfx_id, StrView feedback) {
        const Placement* target = FindMatchingPlacementForHit(area, field, hit, {}, true);
        if (target == nullptr) target = FindMatchingPlacementForHit(area, field, hit, PlacementKind::Actor, false);
        if (target != nullptr) {
            if (!target->script_program.empty() && TriggerPlacementScriptForPersonalHit(field, target->id)) {
                host.PlaySfxCue(sfx_id);
                return;
            }
            if (target->blocks_walk) {
                HideNpcForPlacement(field, target->id);
                host.Flags().Set(kPersonalClearedFlagBase + u32{field.area_id} * 32u + (target->id & 31u));
                host.PlaySfxCue(sfx_id);
                if (!feedback.empty()) host.ShowToast(feedback);
                return;
            }
        }
        host.PlaySfxCue(sfx_id);
    };

    for (const auto& hit : hits) {
        // Shared forage outcomes (Ryu slash, Teepo kick, Peco headbutt).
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

        switch (hit.kind) {
        case field::PersonalEntityKind::RyuSlash:
            if (hit.triggered_switch) mark_switch(hit, "Switch slashed!");
            if (hit.slashed_target && !hit.forage_berries && !hit.forage_caterpillar && hit.bonus_coins == 0u) {
                clear_destructible(hit, sfx::kLeaderAction, "Slashed obstacle!");
            }
            break;
        case field::PersonalEntityKind::ReiLockpick:
            if (hit.unlocked_chest) {
                if (const Placement* chest = FindMatchingPlacementForHit(area, field, hit, PlacementKind::Chest, false);
                    chest != nullptr) {
                    (void)TryOpenChestPlacement(host, field, *chest, true);
                }
            } else if (hit.unlocked_door) {
                if (const Placement* door = FindMatchingPlacementForHit(area, field, hit, PlacementKind::Warp, true);
                    door != nullptr) {
                    const u32 door_flag = kPersonalClearedFlagBase + u32{field.area_id} * 32u + (door->id & 31u);
                    if (!host.Flags().Test(door_flag)) {
                        host.Flags().Set(door_flag);
                        HideNpcForPlacement(field, door->id);
                        host.PlaySfxCue(sfx::kChest);
                        OpenSimpleDialogue(field, host.HeroName(), "Rei picked the lock!");
                    }
                }
            } else if (hit.triggered_switch) {
                mark_switch(hit, "Lock mechanism tripped!");
            }
            break;
        case field::PersonalEntityKind::TeepoKick:
            if (hit.triggered_switch) mark_switch(hit, "Kicked the switch!");
            if (hit.kicked_target && !hit.forage_berries && !hit.forage_caterpillar && hit.bonus_coins == 0u) {
                clear_destructible(hit, sfx::kLeaderAction, "Kicked target!");
            }
            break;
        case field::PersonalEntityKind::NinaWing:
            if (hit.called_birds) {
                host.PlaySfxCue(sfx::kSpell);
                if (hit.hit_placement_id != 0u) {
                    (void)TriggerPlacementScriptForPersonalHit(field, hit.hit_placement_id);
                    host.Flags().Set(kPersonalSwitchFlagBase + u32{field.area_id} * 32u + (hit.hit_placement_id & 31u));
                }
                host.ShowToast("Nina called the birds!");
            }
            if (hit.triggered_switch) mark_switch(hit, "Signal activated!");
            break;
        case field::PersonalEntityKind::MomoCannon:
            if (hit.triggered_switch) mark_switch(hit, "Cannonball hit the switch!");
            if (hit.blasted_target) {
                clear_destructible(hit, static_cast<u16>(story::Id(story::Sfx::CollapseShake)),
                                   "Blasted cracked obstacle!");
            }
            break;
        case field::PersonalEntityKind::PecoHeadbutt:
            if (hit.pushed_rock) {
                (void)TryPushDynamicRockForHit(host, field, area, hit);
            } else if (hit.headbutted_target && !hit.forage_berries && !hit.forage_caterpillar &&
                       hit.bonus_coins == 0u) {
                clear_destructible(hit, sfx::kLeaderAction, "Headbutted target!");
            }
            if (hit.triggered_switch) mark_switch(hit, "Peco knocked the switch!");
            break;
        case field::PersonalEntityKind::GarrPush:
            if (hit.pushed_rock) (void)TryPushDynamicRockForHit(host, field, area, hit);
            if (hit.triggered_switch) mark_switch(hit, "Heavy switch pressed!");
            break;
        case field::PersonalEntityKind::None:
            break;
        }
    }
}

} // namespace bof3::scene
