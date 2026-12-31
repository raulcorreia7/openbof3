#include "games/bof3/bridge/scene/scene_transition.hpp"

#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <type_traits>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "battle/records.h"
#include "engine/state/battle/battle.h"
#include "engine/state/mode/mode.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/enemy.h"
#include "game/game.h"
#include "game/gene.h"
#include "game/state.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "slus/system.h"
#include "sys/actor.h"
#include "sys/cd_format.h"
#include "sys/sched.h"
#include "sys/scratchpad.h"

extern BattleEffect g_BattleEffects__emi_battle_battle_03[BATTLE_EFFECT_COUNT];

void UI_PanelResetTasks(void);
void Actor_ClearAll(void);
void Actor_SpawnFromRecord(u8* script);
void Actor_SpawnBattleEntry(u8* script);
void Actor_ResetMotion(void);
void Actor_StartFacingScript(void);
bool Area_SceneSelectRecord(s32 wanted_id);
s16 Area_HeightSample(s32 x, s32 y);
void Area_InitMapRenderer(void);
bool EMI_IsReady(void);
void EMI_ArchiveLoadFamily(u8 index, u8 family);
void Party_MemberLoadSprite(s32 character_id, s32 party_slot);
void GFX_PaletteResetFades(void);
void GFX_PaletteFreeAllSlots(void);
void SND_SeqStopAll(void);
void SND_SetBankLayout(u32 layout);
}

namespace bof3::bridge {
namespace {

using ::core::i16;
using ::core::u16;

constexpr i32 kPositionFixedShift = 16;
constexpr i32 kPendingTimeoutTicks = 900;
constexpr i32 kWarpBattleTimeoutTicks = 1800;
constexpr u8 kBattleEntryType = 7u;
constexpr u32 kBattleEnemySlotCount = 8u;
constexpr i32 kBattleActorPoolLimit = 30; // g_Actors[0..29] before g_PartyActors[0..3]
constexpr u8 kFallbackEnemyClutBase = 0x08u;
constexpr u32 kEncounterAngelTowerGarr = 31u;
constexpr u16 kSceneIdAngelTowerGarr = 0x0184u;
constexpr u16 kSceneIdAngelTowerCutsceneDragon = 0x01AAu;

struct BossHomeArea {
    u16 encounter_id = 0u;
    u16 area_id = 0u;
    i16 x = -1;
    i16 z = -1;
    i32 encounter_x_fixed = 0;
    i32 encounter_y_fixed = 0;
};

// Maps each of the 35 boss encounters to its authentic disc area carrying PSX_ARENA_ENCOUNTER
// formations, enemy stats, and type-7 battle sprite records, with party stand coordinates
// aligned to each boss's authentic setup_stream coordinates and scroll direction.
constexpr std::array<BossHomeArea, kAuthenticBossCount> kBossHomeAreas{{
    {1u, 24u, 100, 13, 0x640000, 0x0D0000},   // Gary & Mogu (Dauna Mine Whelp)
    {2u, 23u, 30, 26, 0x1E0000, 0x1A0000},    // Nue (Mt. Glaus)
    {4u, 24u, 22, 20, 0x160000, 0x140000},    // Miner & Engineer
    {7u, 2u, 44, 35, 0x2C0000, 0x230000},     // Worker & Operator
    {8u, 27u, 32, 38, 0x200000, 0x260000},    // Torast (McNeil Manor)
    {12u, 28u, 28, 91, 0x1C0000, 0x5B0000},   // Amalgam (McNeil Manor Roof)
    {13u, 11u, 30, 17, 0x1E0000, 0x110000},   // Balio & Sunder (Capture)
    {14u, 26u, 7, 14, 0x070000, 0x0E0000},    // Rocky (McNeil Courtyard)
    {15u, 26u, 64, 39, 0x400000, 0x278000},   // Pooch (McNeil Courtyard)
    {17u, 52u, 62, 32, 0x3E0000, 0x200000},   // Mutant (Dump)
    {18u, 79u, 195, 14, 0xC30000, 0x0E0000},  // Contest Claw
    {21u, 81u, 197, 14, 0xC50000, 0x0E0000},  // Contest Emitai
    {22u, 80u, 198, 15, 0xC60000, 0x0F8000},  // Contest Garr
    {23u, 67u, 29, 29, 0x1D0000, 0x1D0000},   // Bully (Maekyss Gorge)
    {24u, 67u, 29, 29, 0x1D0000, 0x1D0000},   // Stallion (Maekyss Gorge)
    {25u, 92u, 25, 65, 0x190000, 0x410000},   // Beyd Training 1
    {28u, 77u, 46, 6, 0x2E0000, 0x060000},    // Gazer (Lighthouse)
    {29u, 175u, 36, 28, 0x240000, 0x1C8000},  // Dolphin (Fairy Village)
    {30u, 103u, 74, 34, 0x4A0000, 0x220000},  // Gisshan (Mt. Zublo)
    {31u, 85u, 37, 65, 0x258000, 0x410000},   // Garr (Angel Tower)
    {32u, 108u, 28, 65, 0x1C8000, 0x418000},  // Dragon Zombie (Dauna Mine)
    {33u, 35u, 67, 56, 0x430000, 0x380000},   // Weretiger (Ogre Road)
    {34u, 43u, 21, 25, 0x150000, 0x190000},   // Mikba (Checkpoint)
    {35u, 120u, 37, 116, 0x250000, 0x748000}, // Gaist (Cliff)
    {36u, 75u, 34, 26, 0x220000, 0x1A8000},   // Angler (Steel Beach, scena10_00.c:1311)
    {37u, 144u, 40, 29, 0x288000, 0x1D8000},  // Elder (Dragnier)
    {38u, 134u, 52, 37, 0x348000, 0x258000},  // Ammonite (Black Ship)
    {40u, 159u, 7, 24, 0x070000, 0x180000},   // Sample 2
    {42u, 161u, 35, 12, 0x238000, 0x0C0000},  // Sample 4
    {49u, 196u, 24, 22, 0x188000, 0x168000},  // Manmo (Desert)
    {50u, 197u, 11, 114, 0x0B8000, 0x728000}, // Chimera (Myria Station)
    {51u, 142u, 44, 39, 0x2C8000, 0x278000},  // Arwan (Ryu Dream)
    {52u, 172u, 37, 39, 0x258000, 0x278000},  // Dragon Lord (Eden)
    {54u, 119u, 14, 14, 0x0E8000, 0x0E8000},  // Shroom (Hidden Factory)
    {55u, 198u, 23, 18, 0x170000, 0x120000},  // Myria (Myria Station)
}};
static_assert(std::ranges::is_sorted(kBossHomeAreas, {}, &BossHomeArea::encounter_id));

[[nodiscard]] const BossHomeArea* FindBossHomeArea(u32 encounter_id) noexcept {
    for (const auto& entry : kBossHomeAreas) {
        if (entry.encounter_id == encounter_id) return &entry;
    }
    return nullptr;
}

void StopCameraScrollScript() noexcept {
    g_AreaScrollMode = 0u;
    g_AreaScrollStep = 0u;
    g_ScrollActor.base.vars[0] = 0u;
    g_ScrollActor.script_state.flags = 0u;
    g_ScrollActor.script_state.wait_timer = 0u;
    g_ScrollActor.script_state.move_mode = 3u;
}

void ClearWorldMapOverlay() noexcept {
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u) {
        g_GameArea.request_flags &= ~AREA_LOAD_FLAG_WORLD_MAP;
        g_Game.walk_flags &= ~(AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION);
        UI_PanelResetTasks();
    }
}

// Tears down all live battle/cutscene subsystems before requesting a new area:
// - stops battle sequences and restores field SPU bank layout (0) so subsequent
//   area VAB sound banks never fail SsVabOpenHeadSticky in battle layout (1);
// - frees palette animations/fades, clears battle effects and boss hooks, and
//   resets stale field actors so orphaned effect callbacks never survive warps.
void TeardownActiveSceneForWarp() noexcept {
    ClearWorldMapOverlay();
    StopCameraScrollScript();
    if (g_GameMode == GAME_MODE_BATTLE || g_GameMode == GAME_MODE_MESSAGE) {
        SND_SeqStopAll();
        SND_SetBankLayout(0u);
        g_EmiStreamFlags = 0u;
        GFX_PaletteFreeAllSlots();
        GFX_PaletteResetFades();
        std::memset(g_BattleEffects__emi_battle_battle_03, 0, sizeof(g_BattleEffects__emi_battle_battle_03));
        g_Battle.choose_ending_hook = nullptr;
        g_Battle.end_hook = nullptr;
        g_Battle.boss_event_hook = nullptr;
        UI_PanelResetTasks();
        Actor_ClearAll();
        g_GameMode = GAME_MODE_FIELD;
        g_GameEntrySubstate = 0;
        g_AreaDrawMode = GFX_LAYER_FIELD_SCENE;
        g_GameRequest = GAME_REQUEST_IDLE;
        g_Game.walk_flags &= ~(AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION);
        g_Battle.encounter = 0;
        g_Battle.enemy_count = 0;
        g_Battle.living_enemy_count = 0;
        g_Battle.party_count = 0;
        g_Battle.flags = 0;
    }
}

void DispatchAreaWarp(u32 area_id, i32 x, i32 z) {
    TeardownActiveSceneForWarp();
    const u32 tx = static_cast<u32>((x >= 0 ? x : 16) << kPositionFixedShift);
    const u32 tz = static_cast<u32>((z >= 0 ? z : 16) << kPositionFixedShift);
    Game_RequestAreaChange(static_cast<u16>(area_id), tx, tz, 0u);
}

void SeedCharacterIfEmpty(u8 char_id) noexcept {
    if (char_id >= CHAR_ID_SLOT_COUNT) return;
    const u8 slot = g_CharSlot[char_id];
    if (slot >= std::size(g_SaveData.characters)) return;
    Character& chr = g_SaveData.characters[slot];
    chr.character_id = char_id;
    if (chr.stats.max_hp == 0u) {
        chr.level = std::max<u8>(chr.level, 20u);
        chr.stats.max_hp = 500u;
        chr.hp = 500u;
        chr.stats.max_ap = 200u;
        chr.ap = 200u;
        chr.stats.power = std::max<u16>(chr.stats.power, 45u);
        chr.stats.defense = std::max<u16>(chr.stats.defense, 35u);
        chr.stats.agility = std::max<u16>(chr.stats.agility, 30u);
        chr.stats.intelligence = std::max<u16>(chr.stats.intelligence, 35u);
        chr.stats.accuracy = std::max<u8>(chr.stats.accuracy, 95u);
    } else if (chr.hp == 0u) {
        chr.hp = chr.stats.max_hp;
    }
}

constexpr u8 kRetailPartyArchiveCount = 19u;

[[nodiscard]] bool PartyArchiveContainsAll(u8 slot, u8 p0, u8 p1, u8 p2) noexcept {
    if (slot >= kRetailPartyArchiveCount) return false;
    const std::array<u8, PARTY_SLOT_COUNT> members{{p0, p1, p2}};
    for (const u8 cid : members) {
        if (cid == CHAR_ID_BLANK) continue;
        bool found = false;
        for (u32 j = 0u; j < PARTY_SLOT_COUNT; ++j) {
            if (g_PartyArchiveMembers[slot][j] == cid) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

[[nodiscard]] u8 FindPartyArchiveSlot(u8 p0, u8 p1, u8 p2) noexcept {
    for (u8 slot = 0u; slot < kRetailPartyArchiveCount; ++slot) {
        if (PartyArchiveContainsAll(slot, p0, p1, p2)) return slot;
    }
    return CHAR_ID_BLANK;
}

[[nodiscard]] u8 ActivePartyMember(u32 idx) noexcept {
    return (idx < g_Game.party_size && idx < PARTY_SLOT_COUNT) ? g_SaveData.party.order[PARTY_ORDER_BATTLE][idx]
                                                               : CHAR_ID_BLANK;
}

[[nodiscard]] u8 DesiredPartyArchiveSlot() noexcept {
    const u8 p0 = ActivePartyMember(0u);
    const u8 p1 = ActivePartyMember(1u);
    const u8 p2 = ActivePartyMember(2u);
    const u8 cur = g_SaveData.emi_loaded_character_index;
    if (cur != CHAR_ID_BLANK) {
        const u8 loaded = static_cast<u8>(cur & EMI_LOADED_INDEX_MASK);
        if (PartyArchiveContainsAll(loaded, p0, p1, p2)) return loaded;
    }
    const u8 found = FindPartyArchiveSlot(p0, p1, p2);
    return found < kRetailPartyArchiveCount ? found : 0u;
}

void RefreshFieldPartySprites() noexcept {
    auto* const saved_self = g_Self;
    for (u32 i = 0u; i < g_Game.party_size && i < PARTY_SLOT_COUNT; ++i) {
        const u8 cid = g_SaveData.party.order[PARTY_ORDER_FIELD][i];
        if (cid >= CHAR_ID_SLOT_COUNT) continue;
        g_Self = reinterpret_cast<std::remove_reference_t<decltype(g_Self)>>(&g_Game.members[i]);
        Party_MemberLoadSprite(cid, static_cast<s32>(i));
        g_Game.members[i].chr.character_id = cid;
        g_Game.members[i].character_index = g_CharSlot[cid];
    }
    g_Self = saved_self;
}

void EnsureSandboxPartyReady(i32 caster_id) noexcept {
    const bool has_valid_battle_party = g_Game.party_size > 0u &&
                                        g_SaveData.party.order[PARTY_ORDER_BATTLE][0] != CHAR_ID_BLANK &&
                                        g_SaveData.party.order[PARTY_ORDER_BATTLE][0] < CHAR_ID_SLOT_COUNT;
    if (!has_valid_battle_party) {
        const u8 lead = static_cast<u8>((caster_id >= 0 && caster_id <= CHAR_ID_WHELP) ? caster_id : CHAR_ID_RYU_YOUNG);
        const u8 slot = FindPartyArchiveSlot(lead, CHAR_ID_BLANK, CHAR_ID_BLANK);
        const u8 safe_slot = slot < kRetailPartyArchiveCount ? slot : 0u;
        std::array<u8, PARTY_SLOT_COUNT> defaults{{lead, CHAR_ID_BLANK, CHAR_ID_BLANK}};
        u32 out = 1u;
        for (u32 j = 0u; j < PARTY_SLOT_COUNT && out < PARTY_SLOT_COUNT; ++j) {
            const u8 member = g_PartyArchiveMembers[safe_slot][j];
            if (member != lead) defaults[out++] = member;
        }
        for (u32 i = 0u; i < PARTY_SLOT_COUNT; ++i) {
            g_SaveData.party.order[PARTY_ORDER_FIELD][i] = defaults[i];
            g_SaveData.party.order[PARTY_ORDER_BATTLE][i] = defaults[i];
            SeedCharacterIfEmpty(defaults[i]);
        }
        g_Game.party_size = PARTY_SLOT_COUNT;
        return;
    }
    if (caster_id >= 0 && caster_id <= CHAR_ID_WHELP) {
        const auto cid = static_cast<u8>(caster_id);
        bool present = false;
        for (u32 i = 0u; i < g_Game.party_size && i < PARTY_SLOT_COUNT; ++i) {
            if (g_SaveData.party.order[PARTY_ORDER_BATTLE][i] == cid) {
                present = true;
                break;
            }
        }
        if (!present) {
            g_SaveData.party.order[PARTY_ORDER_BATTLE][0] = cid;
            g_SaveData.party.order[PARTY_ORDER_FIELD][0] = cid;
        }
        // Keep the active party within one real EMI party archive so Party_MemberLoadSprite resolves
        // every member's authentic sheet instead of falling back to slot 0.
        if (FindPartyArchiveSlot(ActivePartyMember(0u), ActivePartyMember(1u), ActivePartyMember(2u)) ==
            CHAR_ID_BLANK) {
            const u8 slot = FindPartyArchiveSlot(cid, CHAR_ID_BLANK, CHAR_ID_BLANK);
            const u8 safe_slot = slot < kRetailPartyArchiveCount ? slot : 0u;
            g_SaveData.party.order[PARTY_ORDER_BATTLE][0] = cid;
            g_SaveData.party.order[PARTY_ORDER_FIELD][0] = cid;
            u32 out = 1u;
            for (u32 j = 0u; j < PARTY_SLOT_COUNT && out < g_Game.party_size && out < PARTY_SLOT_COUNT; ++j) {
                const u8 member = g_PartyArchiveMembers[safe_slot][j];
                if (member != cid) {
                    g_SaveData.party.order[PARTY_ORDER_BATTLE][out] = member;
                    g_SaveData.party.order[PARTY_ORDER_FIELD][out] = member;
                    ++out;
                }
            }
        }
    }
    for (u32 i = 0u; i < g_Game.party_size && i < PARTY_SLOT_COUNT; ++i) {
        g_SaveData.party.order[PARTY_ORDER_FIELD][i] = g_SaveData.party.order[PARTY_ORDER_BATTLE][i];
        SeedCharacterIfEmpty(g_SaveData.party.order[PARTY_ORDER_BATTLE][i]);
    }
}

[[nodiscard]] bool IsCasterInBattleParty(i32 caster_id) noexcept {
    if (caster_id < 0 || caster_id > CHAR_ID_WHELP) return true;
    const auto cid = static_cast<u8>(caster_id);
    for (u32 i = 0u; i < g_Game.party_size && i < PARTY_SLOT_COUNT; ++i) {
        if (g_SaveData.party.order[PARTY_ORDER_BATTLE][i] == cid) return true;
    }
    return false;
}

[[nodiscard]] bool IsPartyArchiveValidForCaster(i32 caster_id) noexcept {
    if (!IsCasterInBattleParty(caster_id)) return false;
    const u8 cur = g_SaveData.emi_loaded_character_index;
    if (cur == CHAR_ID_BLANK || (cur & EMI_LOADED_PL) == 0u) return false;
    const u8 loaded = static_cast<u8>(cur & EMI_LOADED_INDEX_MASK);
    return PartyArchiveContainsAll(loaded, ActivePartyMember(0u), ActivePartyMember(1u), ActivePartyMember(2u));
}

[[nodiscard]] i32 EffectiveSandboxCaster(i32 caster_id, u32 spell_id) noexcept {
    if (caster_id >= 0) return caster_id;
    // Accession transforms Ryu (young or adult) via g_BattleDragonArchives.
    if (spell_id == ABILITY_ACCESSION) return CHAR_ID_RYU_YOUNG;
    return -1;
}

// Walks one bounded setup_stream segment (or continuation array in the same overlay)
// without tripping over scenario-branch gates, returning the type-7 boss record whose
// fish_row matches wanted_slot, or updating carry_over if a record crosses into the
// adjacent static region (e.g. AREA026's split courtyard setup stream).
[[nodiscard]] u8* ScanSetupSegmentForBoss(u8* base, usize size, usize& carry_over, bool& hit_stream_end,
                                          u8 wanted_slot) noexcept {
    usize offset = carry_over;
    carry_over = 0u;
    hit_stream_end = false;
    for (u32 steps = 0u; steps < 2048u && offset < size; ++steps) {
        const u8 op = base[offset];
        if (op == 0xFFu) {
            hit_stream_end = true;
            return nullptr;
        }
        if (op < 0xF0u) {
            const u8 type = op >> 4;
            const u8 len = s_ScriptOpcodeLengths[type];
            if (len == 0u) {
                hit_stream_end = true;
                return nullptr;
            }
            if (offset + len <= size) {
                if (type == kBattleEntryType && len >= 0x11u && base[offset + 0x10u] == wanted_slot) {
                    return base + offset;
                }
                offset += len;
            } else {
                carry_over = (offset + len) - size;
                return nullptr;
            }
        } else if (op == 0xF0u || op == 0xF1u) {
            offset += 3u;
        } else if (op == 0xF4u || op == 0xF6u || op == 0xF9u) {
            offset += 2u;
        } else if (op == 0xF5u || op == 0xF7u || op == 0xF8u || op == 0xFAu || op == 0xFDu || op == 0xFEu) {
            offset += 1u;
        } else {
            hit_stream_end = true;
            return nullptr;
        }
    }
    if (offset > size) carry_over = offset - size;
    return nullptr;
}

// Walks the active area's authentic setup_stream bytecode (including contiguous split
// stream segments in the same overlay when the primary region ends mid-stream before 0xFF)
// to locate the real type-7 boss setup record matching fish_row == wanted_slot.
[[nodiscard]] u8* FindAuthenticBossSetupRecord(u8 wanted_slot) noexcept {
    const u32 aid = g_GameArea.area_id;
    if (aid >= AREA_COUNT || g_AreaLoads[aid] == nullptr) return nullptr;
    auto* const primary = static_cast<u8*>(g_AreaLoads[aid]->setup_stream);
    if (primary == nullptr) return nullptr;

    const auto regions = NativeStateRegions();
    usize primary_idx = regions.size();
    for (usize i = 0u; i < regions.size(); ++i) {
        if (regions[i].ResolvedPtr() == primary) {
            primary_idx = i;
            break;
        }
    }

    if (primary_idx < regions.size()) {
        usize carry = 0u;
        bool hit_end = false;
        for (usize k = 0u; k < 4u && (primary_idx + k) < regions.size(); ++k) {
            auto* const seg = static_cast<u8*>(regions[primary_idx + k].ResolvedPtr());
            const usize seg_size = regions[primary_idx + k].ResolvedSize();
            if (seg == nullptr || seg_size == 0u) break;
            if (u8* hit = ScanSetupSegmentForBoss(seg, seg_size, carry, hit_end, wanted_slot); hit != nullptr) {
                return hit;
            }
            if (hit_end) break;
        }
        return nullptr;
    }

    usize carry = 0u;
    bool hit_end = false;
    return ScanSetupSegmentForBoss(primary, 4096u, carry, hit_end, wanted_slot);
}

// Freezes ambient field cutscene scripts across g_Actors[0..29] during sandbox boss entry
// so bystander NPCs (e.g., Contest announcer dialogue in AREA080 or Angel Tower dark fade
// in AREA085) never fire Actor_RunInteractions() mid-entrance and stall Battle_DispatchMode().
void FreezeFieldCutsceneActors() noexcept {
    for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
        Actor& actor = g_Actors[i];
        if ((actor.header.flags & ACTOR_FLAG_IN_USE) == 0u) continue;
        actor.timer = 0xFFu;
        actor.interaction_flags &=
            static_cast<u8>(~(ACTOR_INTERACTION_PENDING | ACTOR_INTERACTION_SCRIPT_REQUEST |
                              ACTOR_INTERACTION_SCRIPT_PENDING | ACTOR_INTERACTION_SCRIPT_RUNNING));
        actor.tint.rgb.r = 0;
        actor.tint.rgb.g = 0;
        actor.tint.rgb.b = 0;
        actor.tint.rgb.flags = 0u;
    }
}

[[nodiscard]] bool IsAngelTowerGarrEncounter(u32 encounter_id) noexcept {
    return encounter_id == kEncounterAngelTowerGarr || g_GameArea.area_id == AREA_ID_ANGEL_TOWER_GARR_FIGHT;
}

[[nodiscard]] u16 ResolveActorSceneDefId(const Actor& actor) noexcept {
    if (g_SceneActorDefs == nullptr) return 0u;
    constexpr usize kMaxSceneRecords = 255u;
    const usize count = std::min<usize>(static_cast<usize>(g_AreaSceneRecordCount), kMaxSceneRecords);
    u16 fallback_id = 0u;
    for (usize i = 0u; i < count; ++i) {
        const AreaActorDef& def = g_SceneActorDefs[i];
        if (def.texture_page != actor.sheet_page || def.texture_v != actor.sheet_row ||
            def.texture_mode != actor.palette_8bit || def.script_section != actor.script_section) {
            continue;
        }
        if (static_cast<u8>(def.clut_select) == actor.clut_select) return def.id;
        if (fallback_id == 0u) fallback_id = def.id;
    }
    return fallback_id;
}

[[nodiscard]] bool HasSceneActorDef(u16 wanted_id) noexcept {
    if (g_SceneActorDefs == nullptr) return false;
    const u32 count = std::min<u32>(static_cast<u32>(g_AreaSceneRecordCount), 255u);
    for (u32 i = 0u; i < count; ++i) {
        if (g_SceneActorDefs[i].id == wanted_id) return true;
    }
    return false;
}

// Fallback for boss areas (such as AREA085 Angel Tower Garr) whose field actor lives in a
// type-0 setup record behind a later scenario branch before area scripts promote vars[3] = 7.
[[nodiscard]] u8* FindNearestAuthenticFieldSetupRecord(i32 origin_x, i32 origin_y, i32 dir_dx, i32 dir_dy,
                                                       u32 encounter_id) noexcept {
    const u32 aid = g_GameArea.area_id;
    if (aid >= AREA_COUNT || g_AreaLoads[aid] == nullptr) return nullptr;
    auto* const primary = static_cast<u8*>(g_AreaLoads[aid]->setup_stream);
    if (primary == nullptr) return nullptr;

    usize size = 4096u;
    for (const StateRegion& reg : NativeStateRegions()) {
        if (reg.ResolvedPtr() == primary && reg.ResolvedSize() > 0u) {
            size = reg.ResolvedSize();
            break;
        }
    }

    constexpr i32 kMaxRadiusCells = 8;
    const i32 ox = origin_x >> kPositionFixedShift;
    const i32 oy = origin_y >> kPositionFixedShift;
    const bool angel_tower_garr = IsAngelTowerGarrEncounter(encounter_id);
    u8* best_rec = nullptr;
    i32 best_score = 0x7FFFFFFF;
    usize offset = 0u;
    for (u32 steps = 0u; steps < 2048u && offset < size; ++steps) {
        const u8 op = primary[offset];
        if (op == 0xFFu) break;
        if (op < 0xF0u) {
            const u8 type = op >> 4;
            const u8 len = s_ScriptOpcodeLengths[type];
            if (len == 0u || offset + len > size) break;
            if (type == 0u && len >= 17u) {
                const u16 sid = static_cast<u16>((static_cast<u16>(primary[offset + 1u]) << 8u) | primary[offset + 2u]);
                if (angel_tower_garr) {
                    if (sid == kSceneIdAngelTowerGarr && HasSceneActorDef(sid)) {
                        return primary + offset;
                    }
                } else if (HasSceneActorDef(sid)) {
                    const i32 dx = static_cast<i32>(primary[offset + 7u]) - ox;
                    const i32 dy = static_cast<i32>(primary[offset + 9u]) - oy;
                    const i32 dist = std::abs(dx) + std::abs(dy);
                    if (dist <= kMaxRadiusCells) {
                        const i32 align_bonus = (dx * dir_dx + dy * dir_dy) > 0 ? -4 : 0;
                        const i32 score = dist * 2 + align_bonus;
                        if (score < best_score) {
                            best_score = score;
                            best_rec = primary + offset;
                        }
                    }
                }
            }
            offset += len;
        } else if (op == 0xF0u || op == 0xF1u) {
            offset += 3u;
        } else if (op == 0xF4u || op == 0xF6u || op == 0xF9u) {
            offset += 2u;
        } else if (op == 0xF5u || op == 0xF7u || op == 0xF8u || op == 0xFAu || op == 0xFDu || op == 0xFEu) {
            offset += 1u;
        } else {
            break;
        }
    }
    return best_rec;
}

[[nodiscard]] i32 FindFreeBossActorSlot() noexcept {
    for (i32 i = kBattleActorPoolLimit - 1; i >= 0; --i) {
        if (g_Actors[i].header.flags == 0u) return i;
    }
    for (i32 i = kBattleActorPoolLimit - 1; i >= 1; --i) {
        if (g_Actors[i].vars[3] != kBattleEntryType && (g_Actors[i].header.flags & ACTOR_FLAG_HIDDEN) != 0u) return i;
    }
    for (i32 i = kBattleActorPoolLimit - 1; i >= 1; --i) {
        if (g_Actors[i].vars[3] != kBattleEntryType) return i;
    }
    return -1;
}

struct BossStageAnchor {
    i32 check_x = 0;
    i32 check_y = 0;
    i32 reanchor_x = 0;
    i32 reanchor_y = 0;
    i32 base_z = 0;
    bool has_group_shift = false;
    i32 group_shift_x = 0;
    i32 group_shift_y = 0;
};

// Reanchors off-screen static disc boss actors (>8 tiles from battle origin) onto the enemy-side
// stage (~5 tiles away from the party) using one shared group shift from the lead off-screen slot
// so multi-enemy formations preserve exact relative spacing and resample ground height.
void EnsureBossActorOnStage(Actor& actor, BossStageAnchor& anchor) noexcept {
    constexpr i32 kMaxBossStageDistTiles = 8;
    const i32 dx = std::abs((actor.pos.x.fixed >> kPositionFixedShift) - (anchor.check_x >> kPositionFixedShift));
    const i32 dy = std::abs((actor.pos.y.fixed >> kPositionFixedShift) - (anchor.check_y >> kPositionFixedShift));
    if ((dx + dy) <= kMaxBossStageDistTiles) return;
    if (!anchor.has_group_shift) {
        anchor.group_shift_x = anchor.reanchor_x - actor.pos.x.fixed;
        anchor.group_shift_y = anchor.reanchor_y - actor.pos.y.fixed;
        anchor.has_group_shift = true;
    }
    const i32 stage_x = actor.pos.x.fixed + anchor.group_shift_x;
    const i32 stage_y = actor.pos.y.fixed + anchor.group_shift_y;
    actor.pos.x.fixed = stage_x;
    actor.pos.y.fixed = stage_y;
    const s16 ground_z = Area_HeightSample(stage_x, stage_y);
    actor.pos.z.fixed = (ground_z != 0) ? (static_cast<i32>(ground_z) << kPositionFixedShift) : anchor.base_z;
}

// Freezes sandbox cutscene route scripts and residual motion (e.g., Myria's sink or Torast's
// walk velocity) before checking off-stage reanchoring.
void FreezeAndAnchorBossActor(Actor& actor, BossStageAnchor& anchor) noexcept {
    actor.timer = 0xFFu;
    actor.vel = {};
    actor.gravity = 0;
    actor.tint.rgb.r = 0;
    actor.tint.rgb.g = 0;
    actor.tint.rgb.b = 0;
    actor.tint.rgb.flags = 0u;
    EnsureBossActorOnStage(actor, anchor);
}

// Stages only active ENCOUNTER_FORMATIONS slots using authentic type-7 setup records when present,
// falling back to Area_SceneSelectRecord(ENCOUNTER_ENEMIES[id].scene_id). Every staged actor is
// guaranteed a valid non-zero CLUT slot so boss palette animations never overwrite UI font CLUT 0.
void StageBossActors(u32 encounter_id, u8 scroll_dir) noexcept {
    static constexpr std::array<i32, 4> kDirDx{{2, 0, -2, 0}};
    static constexpr std::array<i32, 4> kDirDy{{0, 2, 0, -2}};
    constexpr i32 kOffStageReanchorTiles = 5;
    const i32 dir = scroll_dir & 0x3u;
    const i32 base_x = g_AreaCamera.scroll_x.fixed + (kDirDx[static_cast<usize>(dir)] << kPositionFixedShift);
    const i32 base_y = g_AreaCamera.scroll_y.fixed + (kDirDy[static_cast<usize>(dir)] << kPositionFixedShift);
    const i32 base_z = g_Game.members[0].pos.z.fixed;
    const i32 unit_dx = kDirDx[static_cast<usize>(dir)] / 2;
    const i32 unit_dy = kDirDy[static_cast<usize>(dir)] / 2;
    BossStageAnchor stage_anchor{
        .check_x = base_x,
        .check_y = base_y,
        .reanchor_x = g_Game.members[0].pos.x.fixed + ((unit_dx * kOffStageReanchorTiles) << kPositionFixedShift),
        .reanchor_y = g_Game.members[0].pos.y.fixed + ((unit_dy * kOffStageReanchorTiles) << kPositionFixedShift),
        .base_z = base_z,
    };
    const u8 group = encounter_id < BATTLE_ENC_COUNT ? s_BattleEncounters[encounter_id].enemy_group : 0u;
    const EncounterFormation* form = group < 8u ? &ENCOUNTER_FORMATIONS[group] : nullptr;

    for (u8 slot = 0u; slot < kBattleEnemySlotCount; ++slot) {
        if (form != nullptr && form->enemies[slot] == 0xFFu) continue;
        bool exists = false;
        i32 target_idx = -1;
        for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
            if (g_Actors[i].vars[3] == kBattleEntryType && g_Actors[i].fish_row == slot) {
                if ((g_Actors[i].header.flags & ACTOR_FLAG_IN_USE) != 0u && g_Actors[i].range_54.table != nullptr) {
                    g_Actors[i].header.flags &= ~ACTOR_FLAG_HIDDEN;
                    if (g_Actors[i].clut_select == 0u) {
                        g_Actors[i].clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
                    }
                    FreezeAndAnchorBossActor(g_Actors[i], stage_anchor);
                    exists = true;
                } else {
                    target_idx = i;
                }
                break;
            }
        }
        if (exists) continue;
        if (target_idx < 0) target_idx = FindFreeBossActorSlot();
        if (target_idx < 0) continue;

        if (u8* setup_rec = FindAuthenticBossSetupRecord(slot); setup_rec != nullptr) {
            const s16 saved_slot = g_ScratchPad.cells.halves[0];
            auto* const saved_self = g_Self;
            auto* const saved_current = g_CurrentActor;
            g_ScratchPad.cells.halves[0] = static_cast<s16>(target_idx);
            Actor_SpawnBattleEntry(setup_rec);
            g_ScratchPad.cells.halves[0] = saved_slot;
            g_Self = saved_self;
            g_CurrentActor = saved_current;
            Actor& spawned = g_Actors[target_idx];
            spawned.vars[3] = kBattleEntryType;
            spawned.fish_row = slot;
            if (spawned.range_54.table != nullptr) {
                spawned.header.flags = static_cast<u8>((spawned.header.flags | ACTOR_FLAG_IN_USE) & ~ACTOR_FLAG_HIDDEN);
            } else {
                spawned.header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
            }
            if (spawned.clut_select == 0u) spawned.clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
            FreezeAndAnchorBossActor(spawned, stage_anchor);
            continue;
        }

        // For boss areas whose boss actor is promoted dynamically from a field actor by an area
        // script (e.g. AREA085 Angel Tower Garr, whose Enemy::scene_id is 0xFFFF and whose setup
        // record is type 0), promote the authentic field boss actor directly before falling back.
        const bool angel_tower_garr = IsAngelTowerGarrEncounter(encounter_id);
        if (angel_tower_garr) {
            // Hide bystander cutscene teal dragon (0x01AA) so it never overlaps Garr on the arena stage.
            for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
                Actor& bystander = g_Actors[i];
                if ((bystander.header.flags & ACTOR_FLAG_IN_USE) != 0u &&
                    ResolveActorSceneDefId(bystander) == kSceneIdAngelTowerCutsceneDragon) {
                    bystander.header.flags |= ACTOR_FLAG_HIDDEN;
                }
            }
        }
        const auto align_boss_to_stage = [&](Actor& actor) noexcept {
            if (!angel_tower_garr) return;
            const i32 dx = std::abs((actor.pos.x.fixed >> kPositionFixedShift) - (base_x >> kPositionFixedShift));
            const i32 dy = std::abs((actor.pos.y.fixed >> kPositionFixedShift) - (base_y >> kPositionFixedShift));
            if ((dx + dy) > 6) {
                const i32 stage_x = base_x;
                const i32 stage_y = base_y + (1 << kPositionFixedShift);
                actor.pos.x.fixed = stage_x;
                actor.pos.y.fixed = stage_y;
                const s16 ground_z = Area_HeightSample(stage_x, stage_y);
                actor.pos.z.fixed = (ground_z != 0) ? (static_cast<i32>(ground_z) << kPositionFixedShift) : base_z;
            }
            actor.mirror = 1u;
        };

        const u16 enemy_scene_id = (form != nullptr && form->enemies[slot] != 0xFFu)
                                       ? ENCOUNTER_ENEMIES[form->enemies[slot]].scene_id
                                       : 0xFFFFu;
        if (enemy_scene_id == 0xFFFFu) {
            if (const i32 field_idx = FindNearestAuthenticFieldBossActor(
                    g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed, kDirDx[static_cast<usize>(dir)],
                    kDirDy[static_cast<usize>(dir)], encounter_id);
                field_idx >= 0) {
                Actor& promoted = g_Actors[field_idx];
                promoted.vars[3] = kBattleEntryType;
                promoted.fish_row = slot;
                promoted.direction = static_cast<u8>(scroll_dir ^ 2u);
                align_boss_to_stage(promoted);
                promoted.header.flags = static_cast<u8>((promoted.header.flags | ACTOR_FLAG_IN_USE) &
                                                        ~(ACTOR_FLAG_HIDDEN | ACTOR_FLAG_SEMI_TRANSPARENT));
                promoted.timer = 0xFFu;
                promoted.tint.rgb.r = 0;
                promoted.tint.rgb.g = 0;
                promoted.tint.rgb.b = 0;
                promoted.tint.rgb.flags = 0u;
                if (promoted.clut_select == 0u) {
                    promoted.clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
                }
                continue;
            }
            if (u8* field_rec = FindNearestAuthenticFieldSetupRecord(
                    g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed, kDirDx[static_cast<usize>(dir)],
                    kDirDy[static_cast<usize>(dir)], encounter_id);
                field_rec != nullptr) {
                const s16 saved_slot = g_ScratchPad.cells.halves[0];
                auto* const saved_self = g_Self;
                auto* const saved_current = g_CurrentActor;
                g_ScratchPad.cells.halves[0] = static_cast<s16>(target_idx);
                Actor_SpawnFromRecord(field_rec);
                g_ScratchPad.cells.halves[0] = saved_slot;
                g_Self = saved_self;
                g_CurrentActor = saved_current;
                Actor& spawned = g_Actors[target_idx];
                spawned.vars[3] = kBattleEntryType;
                spawned.fish_row = slot;
                spawned.direction = static_cast<u8>(scroll_dir ^ 2u);
                align_boss_to_stage(spawned);
                spawned.timer = 0xFFu;
                spawned.tint.rgb.r = 0;
                spawned.tint.rgb.g = 0;
                spawned.tint.rgb.b = 0;
                spawned.tint.rgb.flags = 0u;
                if (spawned.range_54.table != nullptr) {
                    spawned.header.flags = static_cast<u8>((spawned.header.flags | ACTOR_FLAG_IN_USE) &
                                                           ~(ACTOR_FLAG_HIDDEN | ACTOR_FLAG_SEMI_TRANSPARENT));
                } else {
                    spawned.header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
                }
                if (spawned.clut_select == 0u) spawned.clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
                continue;
            }
        }

        Actor* const target = &g_Actors[target_idx];
        const i32 spread = static_cast<i32>(slot) - 1;
        const i32 pos_x = base_x + ((kDirDy[static_cast<usize>(dir)] != 0 ? spread : 0) << kPositionFixedShift);
        const i32 pos_y = base_y + ((kDirDx[static_cast<usize>(dir)] != 0 ? spread : 0) << kPositionFixedShift);
        auto* const saved_self = g_Self;
        auto* const saved_current = g_CurrentActor;
        g_Self = reinterpret_cast<std::remove_reference_t<decltype(g_Self)>>(target);
        g_CurrentActor = target;
        Actor_ResetMotion();
        bool sprite_missing = true;
        if (angel_tower_garr) {
            sprite_missing = Area_SceneSelectRecord(kSceneIdAngelTowerGarr);
        } else if (form != nullptr && form->enemies[slot] != 0xFFu) {
            sprite_missing = Area_SceneSelectRecord(ENCOUNTER_ENEMIES[form->enemies[slot]].scene_id);
        }
        target->pos.x.fixed = pos_x;
        target->pos.y.fixed = pos_y;
        const s16 ground_z = Area_HeightSample(pos_x, pos_y);
        target->pos.z.fixed = (ground_z != 0) ? (static_cast<i32>(ground_z) << kPositionFixedShift) : base_z;
        target->direction = static_cast<u8>(scroll_dir ^ 2u);
        target->header.mode = 4u;
        target->header.step = 0u;
        target->timer = 0xFFu;
        target->vars[3] = kBattleEntryType;
        target->fish_row = slot;
        if (!sprite_missing) {
            target->header.flags = ACTOR_FLAG_IN_USE;
            Actor_StartFacingScript();
        }
        g_Self = saved_self;
        g_CurrentActor = saved_current;
        if (!sprite_missing && target->range_54.table != nullptr) {
            target->header.flags = static_cast<u8>((target->header.flags | ACTOR_FLAG_IN_USE) & ~ACTOR_FLAG_HIDDEN);
            if (target->clut_select == 0u) target->clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
        } else {
            target->header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
            target->active_flags = 0u;
            target->range_54.table = nullptr;
            target->frame_cells = 0u;
            target->clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
        }
    }
}

struct EncounterOrigin {
    i32 x_fixed = 0;
    i32 y_fixed = 0;
};

[[nodiscard]] EncounterOrigin ResolveEncounterOrigin(u32 encounter_id, bool use_boss_home_override) noexcept {
    EncounterOrigin origin{g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed};
    if (!use_boss_home_override) return origin;
    const BossHomeArea* const home = FindBossHomeArea(encounter_id);
    if (home != nullptr && home->encounter_x_fixed != 0 && home->encounter_y_fixed != 0) {
        origin.x_fixed = home->encounter_x_fixed;
        origin.y_fixed = home->encounter_y_fixed;
    }
    return origin;
}

void BeginAuthenticEncounter(u32 encounter_id, i32 caster_id, bool ensure_sandbox_state) noexcept {
    ClearWorldMapOverlay();
    UI_PanelResetTasks();
    const BattleEncounter& enc_def = s_BattleEncounters[encounter_id];
    const u8 scroll_dir = static_cast<u8>(enc_def.scroll_dir & 0x3u);
    if (ensure_sandbox_state) {
        StopCameraScrollScript();
        GFX_PaletteFreeAllSlots();
        GFX_PaletteResetFades();
        FreezeFieldCutsceneActors();
        EnsureSandboxPartyReady(caster_id);
        const i32 leader_x = g_Game.members[0].pos.x.fixed;
        const i32 leader_y = g_Game.members[0].pos.y.fixed;
        const i32 drift_x = std::abs(g_AreaScrollTargetX - leader_x);
        const i32 drift_y = std::abs(g_AreaScrollTargetY - leader_y);
        const i32 cur_target_x = ((0x800000 - (g_AreaScrollTargetX & ~0x7FFF)) >> 8) - 1;
        const i32 cur_target_y = (0x800000 - (g_AreaScrollTargetY & ~0x7FFF)) >> 8;
        if (drift_x > (4 << kPositionFixedShift) || drift_y > (4 << kPositionFixedShift) ||
            std::abs(cur_target_x - g_AreaCameraX) > 0x400 ||
            std::abs(cur_target_y - static_cast<i32>(g_AreaCameraY)) > 0x400) {
            g_AreaScrollTargetX = leader_x;
            g_AreaScrollTargetY = leader_y;
            Area_InitMapRenderer();
        }
        StageBossActors(encounter_id, scroll_dir);
        FreezeFieldCutsceneActors();
    }
    if (encounter_id < BATTLE_ENC_COUNT) {
        const EncounterOrigin origin = ResolveEncounterOrigin(encounter_id, ensure_sandbox_state);
        Game_BattleStartEncounter(origin.x_fixed, origin.y_fixed, static_cast<s32>(encounter_id));
    }
    g_Battle.encounter = static_cast<u16>(encounter_id);
    g_Battle.scroll_dir = scroll_dir;
    g_Battle.outcome.surprise = 0;
    g_Battle.outcome.options = enc_def.options;
    g_Battle.outcome.result = 0;
    g_Battle.outcome.event_flags = 0;
    g_Battle.phase.mode = BATTLE_MODE_ENTRANCE;
    g_Battle.phase.step = 0;
    g_Battle.phase.sub_step = 0;
    g_Battle.flags = 0;
    g_Battle.enemy_count = 0;
    g_Battle.party_count = 0;
    g_Battle.ui_step = 0;
    g_Battle.ui_mode = 0;
    for (u32 i = 0u; i < BATTLE_PARTY_CHARACTERS_COUNT; ++i) {
        g_Game.members[i].param.vars = 0;
    }
    g_GameRequest = GAME_REQUEST_IDLE;
    g_Game.walk_flags &= ~AREA_WALK_TRANSITION;
    g_AreaCameraHeightDelta = 0;
    const i32 target_x = ((0x800000 - (g_AreaScrollTargetX & ~0x7FFF)) >> 8) - 1;
    const i32 target_y = (0x800000 - (g_AreaScrollTargetY & ~0x7FFF)) >> 8;
    const i32 delta_x = target_x - g_AreaCameraX;
    const i32 delta_y = target_y - static_cast<i32>(g_AreaCameraY);
    if (delta_x != 0 || delta_y != 0) {
        g_AreaCameraX += delta_x % 0x40;
        g_AreaCameraY = static_cast<u32>(static_cast<i32>(g_AreaCameraY) + (delta_y % 0x40));
        g_AreaCameraSpeed = 0x40;
        g_AreaCameraMoving = 1;
    } else {
        g_AreaCameraMoving = 0;
        g_AreaCameraSpeed = 0;
    }
    if (g_EncounterAverageHeight == 0) g_EncounterAverageHeight = g_AreaCameraHeight;
    g_AreaCameraRefreshCount = 2u;
    g_GameEntrySubstate = 0;
    g_GameMode = GAME_MODE_BATTLE;
    ++g_SaveData.battle_count;
}

void ArmSandboxSpell(i32 caster_id, u32 spell_id) {
    if (g_GameMode != GAME_MODE_BATTLE || g_Battle.party_count == 0u || g_Battle.enemy_count == 0u) return;
    u32 slot = 0u;
    if (caster_id >= 0) {
        for (u32 i = 0u; i < g_Battle.party_count && i < BATTLE_PARTY_CHARACTERS_COUNT; ++i) {
            if (g_Game.members[i].chr.character_id == static_cast<u8>(caster_id)) {
                slot = i;
                break;
            }
        }
    }
    auto& caster = g_Game.members[slot].chr;
    caster.stats.max_hp = std::max<u16>(caster.stats.max_hp, 999);
    caster.hp = caster.stats.max_hp;
    caster.stats.max_ap = std::max<u16>(caster.stats.max_ap, 999);
    caster.ap = caster.stats.max_ap;
    caster.stats.agility = std::max<u16>(caster.stats.agility, 999);
    auto& foe = g_BattleEnemyBattlers[0];
    foe.stats.max_hp = std::max<u16>(foe.stats.max_hp, 9999);
    foe.hp = foe.stats.max_hp;

    u8 target = BATTLE_PARTY_CHARACTERS_COUNT;
    if (spell_id == ABILITY_ACCESSION) {
        target = static_cast<u8>(slot);
        if (g_Battle.gene_count == 0u) {
            g_Battle.genes[0] = GENE_FLAME;
            g_Battle.gene_count = 1u;
        }
        u8 char_idx = static_cast<u8>(g_SaveData.emi_loaded_character_index & EMI_LOADED_INDEX_MASK);
        if (char_idx >= 19u || char_idx == 12u) char_idx = 0u;
        g_SaveData.emi_loaded_character_index = char_idx;
    } else if (spell_id < ABILITY_COUNT) {
        const u8 tflags = g_Abilities[spell_id].targeting_flags;
        if ((tflags & ABILITY_TARGET_FLAG_ALL) != 0u) {
            if ((tflags & ABILITY_TARGET_FLAG_BOTH_SIDES) != 0u && (tflags & ABILITY_TARGET_FLAG_SELECT) == 0u) {
                target = BATTLE_TARGET_BOTH_SIDES;
            } else if ((tflags & ABILITY_TARGET_FLAG_OPPONENT) != 0u) {
                target = BATTLE_TARGET_ENEMY_SIDE;
            } else {
                target = BATTLE_TARGET_PARTY_SIDE;
            }
        } else if ((tflags & ABILITY_TARGET_FLAG_OPPONENT) == 0u && (tflags & ABILITY_TARGET_FLAG_BOTH_SIDES) == 0u) {
            target = static_cast<u8>(slot);
        }
    }

    for (u32 i = 0u; i < g_Battle.party_count && i < BATTLE_PARTY_CHARACTERS_COUNT; ++i) {
        auto& member_cmd = g_Game.members[i].u.turn.command;
        if (i == slot) {
            member_cmd.type = BATTLE_COMMAND_ABILITY;
            member_cmd.id = static_cast<u16>(spell_id);
            member_cmd.target = target;
        } else {
            member_cmd.type = BATTLE_COMMAND_DEFEND;
            member_cmd.id = 0u;
            member_cmd.target = g_Game.members[i].slot;
        }
    }
    g_Battle.flags &= ~BATTLE_STATE_COMMAND_ARMED;
    g_Battle.phase.mode = BATTLE_MODE_TURN_SETUP;
    g_Battle.phase.step = 0u;
    g_Battle.phase.sub_step = 0u;
}

[[nodiscard]] bool HasReadyParty() noexcept {
    if (g_Game.party_size == 0u) return false;
    const u8 lead = g_SaveData.party.order[PARTY_ORDER_BATTLE][0];
    return lead != CHAR_ID_BLANK && lead < CHAR_ID_SLOT_COUNT;
}

[[nodiscard]] bool IsAtBossHomeField(const BossHomeArea& home) noexcept {
    if (g_GameMode != GAME_MODE_FIELD || g_GameRequest != GAME_REQUEST_IDLE || g_GameArea.area_id != home.area_id) {
        return false;
    }
    const i32 cur_x = g_Game.members[0].pos.x.fixed >> kPositionFixedShift;
    const i32 cur_y = g_Game.members[0].pos.y.fixed >> kPositionFixedShift;
    return std::abs(cur_x - home.x) <= 4 && std::abs(cur_y - home.z) <= 4;
}

} // namespace

i32 FindNearestAuthenticFieldBossActor(i32 origin_x, i32 origin_y, i32 dir_dx, i32 dir_dy, u32 encounter_id) noexcept {
    constexpr i32 kMaxRadiusCells = 8;
    const i32 ox = origin_x >> kPositionFixedShift;
    const i32 oy = origin_y >> kPositionFixedShift;
    const bool angel_tower_garr = IsAngelTowerGarrEncounter(encounter_id);

    if (angel_tower_garr) {
        i32 garr_idx = -1;
        i32 garr_score = 0x7FFFFFFF;
        for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
            const Actor& a = g_Actors[i];
            if ((a.header.flags & ACTOR_FLAG_IN_USE) == 0u || a.range_54.table == nullptr) continue;
            if (a.vars[3] == kBattleEntryType) continue;
            if (ResolveActorSceneDefId(a) != kSceneIdAngelTowerGarr) continue;
            const i32 dx = (a.pos.x.fixed >> kPositionFixedShift) - ox;
            const i32 dy = (a.pos.y.fixed >> kPositionFixedShift) - oy;
            const i32 dist = std::abs(dx) + std::abs(dy);
            const i32 align_bonus = (dx * dir_dx + dy * dir_dy) > 0 ? -4 : 0;
            const i32 score = dist * 2 + align_bonus;
            if (score < garr_score) {
                garr_score = score;
                garr_idx = i;
            }
        }
        return garr_idx;
    }

    i32 best_idx = -1;
    i32 best_score = 0x7FFFFFFF;
    for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
        const Actor& a = g_Actors[i];
        if ((a.header.flags & ACTOR_FLAG_IN_USE) == 0u || a.range_54.table == nullptr) continue;
        if (a.vars[3] == kBattleEntryType) continue;
        const i32 dx = (a.pos.x.fixed >> kPositionFixedShift) - ox;
        const i32 dy = (a.pos.y.fixed >> kPositionFixedShift) - oy;
        const i32 dist = std::abs(dx) + std::abs(dy);
        if (dist > kMaxRadiusCells) continue;
        // Prefer actors positioned along the battle scroll direction (in front of the party).
        const i32 align_bonus = (dx * dir_dx + dy * dir_dy) > 0 ? -4 : 0;
        const i32 score = dist * 2 + align_bonus;
        if (score < best_score) {
            best_score = score;
            best_idx = i;
        }
    }
    return best_idx;
}

StrView TransitionRejectReasonName(TransitionRejectReason reason) noexcept {
    switch (reason) {
    case TransitionRejectReason::None:
        return "none";
    case TransitionRejectReason::InvalidKind:
        return "invalid_kind";
    case TransitionRejectReason::InvalidArea:
        return "invalid_area";
    case TransitionRejectReason::InvalidEncounter:
        return "invalid_encounter";
    case TransitionRejectReason::InvalidBossIndex:
        return "invalid_boss_index";
    case TransitionRejectReason::InvalidSpell:
        return "invalid_spell";
    case TransitionRejectReason::InvalidCaster:
        return "invalid_caster";
    case TransitionRejectReason::InvalidMode:
        return "invalid_mode";
    case TransitionRejectReason::PartyNotReady:
        return "party_not_ready";
    case TransitionRejectReason::NoActorSlot:
        return "no_actor_slot";
    case TransitionRejectReason::InvalidEnemyPalette:
        return "invalid_enemy_palette";
    case TransitionRejectReason::BlockedByVanillaPolicy:
        return "blocked_by_vanilla_policy";
    }
    return "unknown";
}

u32 BossEncounterForIndex(u32 boss_index) noexcept {
    return CanonicalBossEncounterAt(boss_index);
}

u32 BossHomeAreaForEncounter(u32 encounter_id) noexcept {
    const BossHomeArea* entry = FindBossHomeArea(encounter_id);
    return entry != nullptr ? entry->area_id : 0u;
}

bool SceneTransitionController::CanAcceptFieldWarp() const noexcept {
    return g_SysThreads[0].entry == Game_UpdateMain && g_GameMode == GAME_MODE_FIELD;
}

bool SceneTransitionController::CanAcceptSandboxTransition() const noexcept {
    return g_SysThreads[0].entry == Game_UpdateMain &&
           (g_GameMode == GAME_MODE_FIELD || g_GameMode == GAME_MODE_BATTLE || g_GameMode == GAME_MODE_AREA_LOAD ||
            g_GameMode == GAME_MODE_MESSAGE);
}

TransitionQueryResult SceneTransitionController::Query(const SceneTransitionRequest& request) const noexcept {
    auto reject = [](TransitionRejectReason why) noexcept -> TransitionQueryResult {
        return TransitionQueryResult{.allowed = false, .reason = why};
    };

    if (request.require_enhanced_policy && request.policy.IsVanilla()) {
        return reject(TransitionRejectReason::BlockedByVanillaPolicy);
    }

    switch (request.kind) {
    case TransitionKind::Warp: {
        if (request.area_id >= AREA_COUNT || request.area_id >= kMaxAreaCount) {
            return reject(TransitionRejectReason::InvalidArea);
        }
        if (!CanAcceptFieldWarp()) return reject(TransitionRejectReason::InvalidMode);
        return TransitionQueryResult{
            .allowed = true,
            .reason = TransitionRejectReason::None,
            .resolved_kind = TransitionKind::Warp,
            .target_area = request.area_id,
            .target_x = request.pos_x,
            .target_z = request.pos_z,
            .requires_warp = true,
            .can_dispatch_warp_now = true,
            .staged_clut_base = kFallbackEnemyClutBase,
        };
    }

    case TransitionKind::EnterBattle: {
        if (request.encounter_id == 0u || request.encounter_id >= BATTLE_ENC_COUNT) {
            return reject(TransitionRejectReason::InvalidEncounter);
        }
        if (!CanAcceptFieldWarp()) return reject(TransitionRejectReason::InvalidMode);
        if (!HasReadyParty()) return reject(TransitionRejectReason::PartyNotReady);
        return TransitionQueryResult{
            .allowed = true,
            .reason = TransitionRejectReason::None,
            .resolved_kind = TransitionKind::EnterBattle,
            .encounter_id = request.encounter_id,
            .staged_clut_base = kFallbackEnemyClutBase,
        };
    }

    case TransitionKind::EnterBoss: {
        if (request.boss_index >= kAuthenticBossCount) {
            return reject(TransitionRejectReason::InvalidBossIndex);
        }
        const u32 enc = BossEncounterForIndex(request.boss_index);
        if (enc == 0u || enc >= BATTLE_ENC_COUNT) {
            return reject(TransitionRejectReason::InvalidEncounter);
        }
        if (!CanAcceptSandboxTransition()) return reject(TransitionRejectReason::InvalidMode);
        if (const BossHomeArea* home = FindBossHomeArea(enc);
            home != nullptr && home->area_id != 0u && !IsAtBossHomeField(*home)) {
            const bool can_dispatch_now =
                g_GameMode == GAME_MODE_FIELD && g_GameRequest == GAME_REQUEST_IDLE && EMI_IsReady();
            return TransitionQueryResult{
                .allowed = true,
                .reason = TransitionRejectReason::None,
                .resolved_kind = TransitionKind::EnterBattleAfterWarp,
                .target_area = home->area_id,
                .target_x = home->x,
                .target_z = home->z,
                .encounter_id = enc,
                .requires_warp = true,
                .can_dispatch_warp_now = can_dispatch_now,
                .staged_clut_base = kFallbackEnemyClutBase,
            };
        }
        if (FindFreeBossActorSlot() < 0) return reject(TransitionRejectReason::NoActorSlot);
        return TransitionQueryResult{
            .allowed = true,
            .reason = TransitionRejectReason::None,
            .resolved_kind = TransitionKind::EnterBattle,
            .encounter_id = enc,
            .staged_clut_base = kFallbackEnemyClutBase,
        };
    }

    case TransitionKind::SpellSandbox: {
        if (request.spell_id == 0u || request.spell_id >= ABILITY_COUNT) {
            return reject(TransitionRejectReason::InvalidSpell);
        }
        if (request.encounter_id == 0u || request.encounter_id >= BATTLE_ENC_COUNT) {
            return reject(TransitionRejectReason::InvalidEncounter);
        }
        if (request.caster_id != -1 && (request.caster_id < 0 || request.caster_id > CHAR_ID_WHELP)) {
            return reject(TransitionRejectReason::InvalidCaster);
        }
        if (!CanAcceptSandboxTransition()) return reject(TransitionRejectReason::InvalidMode);
        const i32 eff_caster = EffectiveSandboxCaster(request.caster_id, request.spell_id);
        const bool need_caster_reload = !IsPartyArchiveValidForCaster(eff_caster);
        if (const BossHomeArea* home = FindBossHomeArea(request.encounter_id);
            home != nullptr && home->area_id != 0u && (!IsAtBossHomeField(*home) || need_caster_reload)) {
            const bool can_dispatch_now =
                g_GameMode == GAME_MODE_FIELD && g_GameRequest == GAME_REQUEST_IDLE && EMI_IsReady();
            return TransitionQueryResult{
                .allowed = true,
                .reason = TransitionRejectReason::None,
                .resolved_kind = TransitionKind::SpellSandboxAfterWarp,
                .target_area = home->area_id,
                .target_x = home->x,
                .target_z = home->z,
                .encounter_id = request.encounter_id,
                .spell_id = request.spell_id,
                .caster_id = request.caster_id,
                .requires_warp = true,
                .can_dispatch_warp_now = can_dispatch_now,
                .staged_clut_base = kFallbackEnemyClutBase,
            };
        }
        if (FindFreeBossActorSlot() < 0) return reject(TransitionRejectReason::NoActorSlot);
        return TransitionQueryResult{
            .allowed = true,
            .reason = TransitionRejectReason::None,
            .resolved_kind = TransitionKind::SpellSandbox,
            .encounter_id = request.encounter_id,
            .spell_id = request.spell_id,
            .caster_id = request.caster_id,
            .staged_clut_base = kFallbackEnemyClutBase,
        };
    }

    default:
        return reject(TransitionRejectReason::InvalidKind);
    }
}

TransitionQueryResult SceneTransitionController::Execute(const SceneTransitionRequest& request) {
    TransitionQueryResult plan = Query(request);
    if (!plan.allowed) return plan;
    if (plan.staged_clut_base == 0u) {
        plan.allowed = false;
        plan.reason = TransitionRejectReason::InvalidEnemyPalette;
        return plan;
    }

    switch (plan.resolved_kind) {
    case TransitionKind::Warp:
        DispatchAreaWarp(plan.target_area, plan.target_x, plan.target_z);
        m_pending = {
            .kind = TransitionKind::Warp,
            .area_id = plan.target_area,
            .pos_x = plan.target_x,
            .pos_z = plan.target_z,
            .ticks_remaining = kPendingTimeoutTicks,
            .warp_dispatched = true,
        };
        return plan;

    case TransitionKind::EnterBattle:
        BeginAuthenticEncounter(plan.encounter_id, -1, request.kind == TransitionKind::EnterBoss);
        m_pending = {
            .kind = TransitionKind::EnterBattle,
            .encounter_id = plan.encounter_id,
            .ticks_remaining = kPendingTimeoutTicks,
        };
        return plan;

    case TransitionKind::EnterBattleAfterWarp:
        if (plan.can_dispatch_warp_now) DispatchAreaWarp(plan.target_area, plan.target_x, plan.target_z);
        m_pending = {
            .kind = TransitionKind::EnterBattleAfterWarp,
            .area_id = plan.target_area,
            .pos_x = plan.target_x,
            .pos_z = plan.target_z,
            .encounter_id = plan.encounter_id,
            .ticks_remaining = kWarpBattleTimeoutTicks,
            .warp_dispatched = plan.can_dispatch_warp_now,
            .saw_area_load = false,
        };
        return plan;

    case TransitionKind::SpellSandbox: {
        const i32 effective_caster = EffectiveSandboxCaster(plan.caster_id, plan.spell_id);
        BeginAuthenticEncounter(plan.encounter_id, effective_caster, true);
        m_pending = {
            .kind = TransitionKind::SpellSandbox,
            .encounter_id = plan.encounter_id,
            .spell_id = plan.spell_id,
            .caster_id = effective_caster,
            .ticks_remaining = kPendingTimeoutTicks,
        };
        return plan;
    }

    case TransitionKind::SpellSandboxAfterWarp: {
        const i32 effective_caster = EffectiveSandboxCaster(plan.caster_id, plan.spell_id);
        EnsureSandboxPartyReady(effective_caster);
        if (plan.can_dispatch_warp_now) DispatchAreaWarp(plan.target_area, plan.target_x, plan.target_z);
        m_pending = {
            .kind = TransitionKind::SpellSandboxAfterWarp,
            .area_id = plan.target_area,
            .pos_x = plan.target_x,
            .pos_z = plan.target_z,
            .encounter_id = plan.encounter_id,
            .spell_id = plan.spell_id,
            .caster_id = effective_caster,
            .ticks_remaining = kWarpBattleTimeoutTicks,
            .party_archive_stage = 0u,
            .warp_dispatched = plan.can_dispatch_warp_now,
            .saw_area_load = false,
        };
        return plan;
    }

    default:
        plan.allowed = false;
        plan.reason = TransitionRejectReason::InvalidKind;
        return plan;
    }
}

bool SceneTransitionController::RequestWarp(u32 area_id, i32 x, i32 z) {
    return Execute(SceneTransitionRequest{
                       .kind = TransitionKind::Warp,
                       .area_id = area_id,
                       .pos_x = x,
                       .pos_z = z,
                       .policy = m_policy,
                   })
        .allowed;
}

bool SceneTransitionController::RequestEncounter(u32 encounter_id) {
    return Execute(SceneTransitionRequest{
                       .kind = TransitionKind::EnterBattle,
                       .encounter_id = encounter_id,
                       .policy = m_policy,
                   })
        .allowed;
}

bool SceneTransitionController::RequestBoss(u32 boss_index, u32& out_encounter, u32& out_area) {
    out_encounter = 0u;
    out_area = 0u;
    const TransitionQueryResult res = Execute(SceneTransitionRequest{
        .kind = TransitionKind::EnterBoss,
        .boss_index = boss_index,
        .policy = m_policy,
    });
    if (!res.allowed) return false;
    out_encounter = res.encounter_id;
    out_area = res.target_area;
    return true;
}

bool SceneTransitionController::RequestSpellSandbox(i32 caster_id, u32 spell_id, u32 encounter_id, u32& out_area) {
    out_area = 0u;
    const TransitionQueryResult res = Execute(SceneTransitionRequest{
        .kind = TransitionKind::SpellSandbox,
        .encounter_id = encounter_id,
        .spell_id = spell_id,
        .caster_id = caster_id,
        .policy = m_policy,
    });
    if (!res.allowed) return false;
    out_area = res.target_area;
    return true;
}

void SceneTransitionController::Tick() {
    if (m_pending.kind == TransitionKind::None) return;
    if (--m_pending.ticks_remaining <= 0) {
        m_pending = {};
        return;
    }

    if (m_pending.kind == TransitionKind::Warp) {
        if (g_GameArea.area_id == m_pending.area_id && g_GameMode == GAME_MODE_FIELD) m_pending = {};
        return;
    }

    if (m_pending.kind == TransitionKind::EnterBattleAfterWarp ||
        m_pending.kind == TransitionKind::SpellSandboxAfterWarp) {
        if (!m_pending.warp_dispatched) {
            if (g_GameMode == GAME_MODE_AREA_LOAD || !EMI_IsReady()) return;
            DispatchAreaWarp(m_pending.area_id, m_pending.pos_x, m_pending.pos_z);
            m_pending.warp_dispatched = true;
            m_pending.saw_area_load = false;
            return;
        }
        if (g_GameMode == GAME_MODE_AREA_LOAD) {
            m_pending.saw_area_load = true;
            return;
        }
        if ((g_GameMode == GAME_MODE_FIELD || (m_pending.saw_area_load && g_GameMode == GAME_MODE_MESSAGE)) &&
            g_GameRequest == GAME_REQUEST_IDLE && EMI_IsReady()) {
            const i32 cur_x = g_Game.members[0].pos.x.fixed >> kPositionFixedShift;
            const i32 cur_y = g_Game.members[0].pos.y.fixed >> kPositionFixedShift;
            const bool arrived = g_GameArea.area_id == m_pending.area_id &&
                                 (m_pending.saw_area_load ||
                                  (std::abs(cur_x - m_pending.pos_x) <= 4 && std::abs(cur_y - m_pending.pos_z) <= 4));
            if (!arrived) {
                DispatchAreaWarp(m_pending.area_id, m_pending.pos_x, m_pending.pos_z);
                m_pending.saw_area_load = false;
                return;
            }
            const bool is_spell = m_pending.kind == TransitionKind::SpellSandboxAfterWarp;
            const u32 enc = m_pending.encounter_id;
            const i32 caster = m_pending.caster_id;
            const u32 spell = m_pending.spell_id;
            EnsureSandboxPartyReady(caster);
            const u8 wanted_slot = DesiredPartyArchiveSlot();
            const u8 loaded = g_SaveData.emi_loaded_character_index;
            const bool archive_matches = loaded != CHAR_ID_BLANK && (loaded & EMI_LOADED_INDEX_MASK) == wanted_slot;
            const bool pl_loaded = archive_matches && (loaded & EMI_LOADED_PL) != 0u;
            if (!archive_matches && m_pending.party_archive_stage == 0u) {
                EMI_ArchiveLoadFamily(wanted_slot, EMI_FAMILY_PLP);
                m_pending.party_archive_stage = 1u;
                return;
            }
            if (m_pending.party_archive_stage == 1u || (!pl_loaded && m_pending.party_archive_stage == 0u)) {
                EMI_ArchiveLoadFamily(wanted_slot, EMI_FAMILY_PL);
                m_pending.party_archive_stage = 2u;
                return;
            }
            m_pending.party_archive_stage = 0u;
            RefreshFieldPartySprites();
            BeginAuthenticEncounter(enc, caster, true);
            m_pending = {
                .kind = is_spell ? TransitionKind::SpellSandbox : TransitionKind::EnterBattle,
                .encounter_id = enc,
                .spell_id = spell,
                .caster_id = caster,
                .ticks_remaining = kWarpBattleTimeoutTicks,
            };
        }
        return;
    }

    if (m_pending.kind == TransitionKind::EnterBattle) {
        if (g_GameMode == GAME_MODE_BATTLE) {
            // Skip Beyd Training 1's blocking opening tutorial dialogues (MSG_BOSS025_025 and
            // MSG_BOSS025_026) when entering via dev sandbox, keeping bit 2 for Beyd's ready stance.
            if (g_Battle.encounter == BATTLE_ENC_BEYD_TRAINING_1 && g_Battle.phase.mode == BATTLE_MODE_ENTRANCE &&
                g_Battle.phase.step >= 1u) {
                g_Battle.boss_flags |= 0x05u;
            }
            if (g_Battle.phase.mode != BATTLE_MODE_ENTRANCE) m_pending = {};
        }
        return;
    }

    if (m_pending.kind == TransitionKind::SpellSandbox) {
        // Wait for step >= 2 so Battle_NextCommandMember has populated g_BattleEventSlots[0].payload
        // (prevents Battle_CountMessageChars(NULL) when BMagic_AccessionInit sets g_BattleMessageState=1).
        if (g_GameMode == GAME_MODE_BATTLE && g_Battle.phase.mode == BATTLE_MODE_COMMANDS &&
            g_Battle.phase.step >= 2u && g_Battle.enemy_count > 0u && g_Battle.party_count > 0u && EMI_IsReady()) {
            ArmSandboxSpell(m_pending.caster_id, m_pending.spell_id);
            m_pending = {};
        }
    }
}

} // namespace bof3::bridge
