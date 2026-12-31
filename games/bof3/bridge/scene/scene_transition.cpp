#include "games/bof3/bridge/scene/scene_transition.hpp"

#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/native_runtime.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <span>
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
using ::core::i64;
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
    i32 camera_x_fixed = 0;
    i32 camera_y_fixed = 0;
    i16 camera_offset_y = 0;
    bool preserve_camera = false;
};

// Maps each of the 35 boss encounters to its authentic disc area carrying PSX_ARENA_ENCOUNTER
// formations, enemy stats, and type-7 battle sprite records, with party stand coordinates,
// canonical Q16.16 trigger origins, optional retail pre-entry camera scroll targets, and
// signed g_AreaCameraOffsetY values from encounter_table.json (never written to angle.vz).
constexpr std::array<BossHomeArea, kAuthenticBossCount> kBossHomeAreas{{
    {1u, 24u, 100, 13, 0x640000, 0x0D0000, 0, 0, 0, false},                  // Gary & Mogu (Dauna Mine Whelp)
    {2u, 23u, 30, 26, 0x1E0000, 0x1A0000, 0, 0, 0, false},                   // Nue (Mt. Glaus)
    {4u, 24u, 22, 20, 0x160000, 0x140000, 0, 0, 0, false},                   // Miner & Engineer
    {7u, 2u, 44, 35, 0x2C0000, 0x230000, 0x2F0000, 0x230000, 0, false},      // Worker & Operator (area002 route 1)
    {8u, 27u, 32, 38, 0x200000, 0x260000, 0, 0, 0, true},                    // Torast (McNeil Manor, preserved)
    {12u, 28u, 28, 91, 0x1C0000, 0x5B0000, 0, 0, 0, false},                  // Amalgam (McNeil Manor Roof)
    {13u, 11u, 30, 17, 0x1E0000, 0x110000, 0, 0, 0, false},                  // Balio & Sunder (Capture)
    {14u, 26u, 7, 14, 0x070000, 0x0E0000, 0, 0, 0, false},                   // Rocky (McNeil Courtyard)
    {15u, 26u, 64, 39, 0x400000, 0x278000, 0, 0, 0, false},                  // Pooch (McNeil Courtyard)
    {17u, 52u, 62, 32, 0x3E0000, 0x200000, 0, 0, 0, false},                  // Mutant (Dump)
    {18u, 79u, 195, 14, 0xC30000, 0x0E0000, 0, 0, 100, false},               // Contest Claw
    {21u, 81u, 197, 14, 0xC50000, 0x0E0000, 0, 0, 100, false},               // Contest Emitai
    {22u, 80u, 198, 15, 0xC60000, 0x0F8000, 0, 0, 0, false},                 // Contest Garr
    {23u, 67u, 29, 29, 0x1D0000, 0x1D0000, 0, 0, 0, false},                  // Bully (Maekyss Gorge)
    {24u, 67u, 29, 29, 0x1D0000, 0x1D0000, 0, 0, 0, false},                  // Stallion (Maekyss Gorge)
    {25u, 92u, 25, 65, 0x190000, 0x410000, 0x190000, 0x3D0000, 0, false},    // Beyd Training 1 (area092 route 1)
    {28u, 77u, 46, 6, 0x2E0000, 0x060000, 0x298000, 0x048000, 229, false},   // Gazer (area077 cam script 1)
    {29u, 175u, 36, 28, 0x240000, 0x1C8000, 0, 0, 0, false},                 // Dolphin (Fairy Village)
    {30u, 103u, 74, 34, 0x4A0000, 0x220000, 0x4B0000, 0x1C0000, 142, false}, // Gisshan (area103 route 0)
    {31u, 85u, 37, 65, 0x258000, 0x410000, 0, 0, 0, true},                   // Garr (Angel Tower, preserved)
    {32u, 108u, 28, 65, 0x1C8000, 0x418000, 0, 0, 0, false},                 // Dragon Zombie (Dauna Mine)
    {33u, 35u, 67, 56, 0x430000, 0x380000, 0x3F0000, 0x370000, 0, false},    // Weretiger (area035 cam script 0)
    {34u, 43u, 21, 25, 0x150000, 0x190000, 0, 0, 0, false},                  // Mikba (Checkpoint)
    {35u, 120u, 37, 116, 0x250000, 0x748000, 0x220000, 0x748000, 96, false}, // Gaist (area120 cam script 1)
    {36u, 75u, 34, 26, 0x220000, 0x1A8000, 0, 0, 45, true},                  // Angler (Steel Beach, preserved)
    {37u, 144u, 40, 29, 0x288000, 0x1D8000, 0x240000, 0x1C8000, 48, false},  // Elder (scena13:178-179)
    {38u, 134u, 52, 37, 0x348000, 0x258000, 0, 0, 180, false},               // Ammonite (Black Ship)
    {40u, 159u, 7, 24, 0x070000, 0x180000, 0x050000, 0x140000, 0, false},    // Sample 2 (g_SampleEncounters[1])
    {42u, 161u, 35, 12, 0x238000, 0x0C0000, 0x218000, 0x070000, 0, false},   // Sample 4 (g_SampleEncounters[3])
    {49u, 196u, 24, 22, 0x188000, 0x168000, 0, 0, 45, false},                // Manmo (Desert)
    {50u, 197u, 11, 114, 0x0B8000, 0x728000, 0, 0, 0, false},                // Chimera (Myria Station)
    {51u, 142u, 44, 39, 0x2C8000, 0x278000, 0, 0, 62, false},                // Arwan (Ryu Dream)
    {52u, 172u, 37, 39, 0x258000, 0x278000, 0, 0, 0, false},                 // Dragon Lord (Eden)
    {54u, 119u, 14, 14, 0x0E8000, 0x0E8000, 0, 0, 33, false},                // Shroom (Hidden Factory)
    {55u, 198u, 23, 18, 0x170000, 0x120000, 0, 0, 230, false},               // Myria (Myria Station)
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
    g_AreaCameraOffsetY = 0;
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

[[nodiscard]] usize SetupControlOpcodeLength(u8 op) noexcept {
    if (op == 0xF0u || op == 0xF1u) return 3u;
    if (op == 0xF4u || op == 0xF6u || op == 0xF9u) return 2u;
    if (op == 0xF5u || op == 0xF7u || op == 0xF8u || op == 0xFAu || op == 0xFDu || op == 0xFEu) return 1u;
    return 0u;
}

struct FieldSetupSearchContext {
    i32 origin_x = 0;
    i32 origin_y = 0;
    i32 dir_dx = 0;
    i32 dir_dy = 0;
    u32 encounter_id = 0u;
    std::span<const u8* const> claimed_records{};
};

// Fallback for boss areas (such as AREA085 Angel Tower Garr) whose field actor lives in a
// type-0 setup record behind a later scenario branch before area scripts promote vars[3] = 7.
// Skips any record pointers already claimed by earlier enemy slots in the same encounter.
[[nodiscard]] u8* FindNearestAuthenticFieldSetupRecord(const FieldSetupSearchContext& ctx) noexcept {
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
    const i32 ox = ctx.origin_x >> kPositionFixedShift;
    const i32 oy = ctx.origin_y >> kPositionFixedShift;
    const bool angel_tower_garr = IsAngelTowerGarrEncounter(ctx.encounter_id);
    u8* best_rec = nullptr;
    i32 best_score = 0x7FFFFFFF;
    for (usize offset = 0u, steps = 0u; steps < 2048u && offset < size; ++steps) {
        const u8 op = primary[offset];
        if (op == 0xFFu) break;
        if (op >= 0xF0u) {
            const usize step = SetupControlOpcodeLength(op);
            if (step == 0u) break;
            offset += step;
            continue;
        }
        const u8 type = op >> 4;
        const u8 len = s_ScriptOpcodeLengths[type];
        if (len == 0u || offset + len > size) break;
        u8* const candidate = primary + offset;
        offset += len;
        if (type != 0u || len < 17u) continue;
        if (std::ranges::find(ctx.claimed_records, candidate) != ctx.claimed_records.end()) continue;
        const u16 sid = static_cast<u16>((static_cast<u16>(candidate[1u]) << 8u) | candidate[2u]);
        if (!HasSceneActorDef(sid)) continue;
        if (angel_tower_garr) {
            if (sid == kSceneIdAngelTowerGarr) return candidate;
            continue;
        }
        const i32 dx = static_cast<i32>(candidate[7u]) - ox;
        const i32 dy = static_cast<i32>(candidate[9u]) - oy;
        const i32 dist = std::abs(dx) + std::abs(dy);
        if (dist > kMaxRadiusCells) continue;
        const i32 score = dist * 2 + ((dx * ctx.dir_dx + dy * ctx.dir_dy) > 0 ? -4 : 0);
        if (score < best_score) {
            best_score = score;
            best_rec = candidate;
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
// so multi-enemy formations preserve exact relative spacing and authored lava-plane / relative Z.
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
    const i32 orig_z = actor.pos.z.fixed;
    const i32 orig_ground_z = static_cast<i32>(Area_HeightSample(actor.pos.x.fixed, actor.pos.y.fixed))
                              << kPositionFixedShift;
    const i32 stage_x = actor.pos.x.fixed + anchor.group_shift_x;
    const i32 stage_y = actor.pos.y.fixed + anchor.group_shift_y;
    actor.pos.x.fixed = stage_x;
    actor.pos.y.fixed = stage_y;
    if (orig_z < 0) {
        // Preserve authored negative/submerged/lava-plane Z (e.g. Mt. Zublo serpents at z = -256).
        actor.pos.z.fixed = orig_z;
        return;
    }
    const i32 z_delta = orig_z - orig_ground_z;
    const s16 ground_z = Area_HeightSample(stage_x, stage_y);
    const i32 new_base_z = (ground_z != 0) ? (static_cast<i32>(ground_z) << kPositionFixedShift) : anchor.base_z;
    actor.pos.z.fixed = new_base_z + z_delta;
}

void FinalizeStagedBossFlags(Actor& actor, u8 slot, bool clear_semi_transparent) noexcept {
    actor.vars[3] = kBattleEntryType;
    actor.fish_row = slot;
    actor.timer = 0xFFu;
    actor.vel = {};
    actor.gravity = 0;
    actor.tint.rgb.r = 0;
    actor.tint.rgb.g = 0;
    actor.tint.rgb.b = 0;
    actor.tint.rgb.flags = 0u;
    const u8 clear_mask =
        static_cast<u8>(ACTOR_FLAG_HIDDEN | (clear_semi_transparent ? ACTOR_FLAG_SEMI_TRANSPARENT : 0u));
    if (actor.range_54.table != nullptr) {
        actor.header.flags = static_cast<u8>((actor.header.flags | ACTOR_FLAG_IN_USE) & ~clear_mask);
    } else {
        actor.header.flags = ACTOR_FLAG_IN_USE | ACTOR_FLAG_HIDDEN;
    }
    if (actor.clut_select == 0u) actor.clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
}

struct SharedBossCloneContext {
    u8 slot = 0u;
    u8 scroll_dir = 0u;
    i32 unit_dx = 0;
    i32 unit_dy = 0;
    i32 leader_x = 0;
    i32 leader_y = 0;
    i32 fallback_base_z = 0;
};

[[nodiscard]] bool IsStagePositionClear(i32 cand_x, i32 cand_y, const SharedBossCloneContext& ctx,
                                        i32 min_actor_dist_tiles) noexcept {
    const i32 cx = cand_x >> kPositionFixedShift;
    const i32 cy = cand_y >> kPositionFixedShift;
    const i32 lx = ctx.leader_x >> kPositionFixedShift;
    const i32 ly = ctx.leader_y >> kPositionFixedShift;
    if ((std::abs(cx - lx) + std::abs(cy - ly)) < 3) return false;
    for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
        const Actor& other = g_Actors[i];
        if ((other.header.flags & ACTOR_FLAG_IN_USE) == 0u || other.vars[3] != kBattleEntryType) continue;
        const i32 ox = other.pos.x.fixed >> kPositionFixedShift;
        const i32 oy = other.pos.y.fixed >> kPositionFixedShift;
        if ((std::abs(cx - ox) + std::abs(cy - oy)) < min_actor_dist_tiles) return false;
    }
    return true;
}

[[nodiscard]] std::pair<i32, i32> PickNonOverlappingFormationPos(const Actor& donor,
                                                                 const SharedBossCloneContext& ctx) noexcept {
    const i32 perp_x = -ctx.unit_dy;
    const i32 perp_y = ctx.unit_dx;
    static constexpr std::array<std::pair<i32, i32>, 10> kFormationOffsets{{
        {0, -3},
        {0, 3},
        {2, -2},
        {2, 2},
        {-2, -2},
        {-2, 2},
        {3, 0},
        {-3, 0},
        {0, -2},
        {0, 2},
    }};
    for (const i32 min_dist : {3, 2}) {
        for (const bool require_floor : {true, false}) {
            for (const auto [fwd, side] : kFormationOffsets) {
                const i32 cand_x = donor.pos.x.fixed + ((fwd * ctx.unit_dx + side * perp_x) << kPositionFixedShift);
                const i32 cand_y = donor.pos.y.fixed + ((fwd * ctx.unit_dy + side * perp_y) << kPositionFixedShift);
                if (!IsStagePositionClear(cand_x, cand_y, ctx, min_dist)) continue;
                if (require_floor && Area_HeightSample(cand_x, cand_y) == 0) continue;
                return {cand_x, cand_y};
            }
        }
    }
    return {donor.pos.x.fixed + ((perp_x * 3) << kPositionFixedShift),
            donor.pos.y.fixed + ((perp_y * 3) << kPositionFixedShift)};
}

// Clones scene art from an already-claimed field setup actor for a subsequent enemy slot without
// calling Actor_SpawnFromRecord twice on the same record pointer, placing the clone at a distinct
// non-overlapping formation offset on authored floor geometry.
void CloneSharedFieldBossActor(const Actor& donor, Actor& target, const SharedBossCloneContext& ctx) noexcept {
    target = donor;
    const auto [chosen_x, chosen_y] = PickNonOverlappingFormationPos(donor, ctx);
    const i32 donor_z = donor.pos.z.fixed;
    const i32 donor_ground_z = static_cast<i32>(Area_HeightSample(donor.pos.x.fixed, donor.pos.y.fixed))
                               << kPositionFixedShift;
    target.pos.x.fixed = chosen_x;
    target.pos.y.fixed = chosen_y;
    target.walk_dest_x = chosen_x;
    target.walk_dest_y = chosen_y;
    if (donor_z < 0) {
        target.pos.z.fixed = donor_z;
    } else {
        const s16 ground_z = Area_HeightSample(chosen_x, chosen_y);
        const i32 new_base_z =
            (ground_z != 0) ? (static_cast<i32>(ground_z) << kPositionFixedShift) : ctx.fallback_base_z;
        target.pos.z.fixed = new_base_z + (donor_z - donor_ground_z);
    }
    target.direction = static_cast<u8>(ctx.scroll_dir ^ 2u);
    FinalizeStagedBossFlags(target, ctx.slot, true);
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

[[nodiscard]] bool TryReuseExistingBossSlot(u8 slot, BossStageAnchor& anchor, i32& out_target_idx) noexcept {
    for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
        if (g_Actors[i].vars[3] != kBattleEntryType || g_Actors[i].fish_row != slot) continue;
        if ((g_Actors[i].header.flags & ACTOR_FLAG_IN_USE) != 0u && g_Actors[i].range_54.table != nullptr) {
            g_Actors[i].header.flags &= ~ACTOR_FLAG_HIDDEN;
            if (g_Actors[i].clut_select == 0u) g_Actors[i].clut_select = static_cast<u8>(kFallbackEnemyClutBase + slot);
            FreezeAndAnchorBossActor(g_Actors[i], anchor);
            return true;
        }
        out_target_idx = i;
        return false;
    }
    return false;
}

void HideAngelTowerCutsceneDragon() noexcept {
    for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
        Actor& bystander = g_Actors[i];
        if ((bystander.header.flags & ACTOR_FLAG_IN_USE) != 0u &&
            ResolveActorSceneDefId(bystander) == kSceneIdAngelTowerCutsceneDragon) {
            bystander.header.flags |= ACTOR_FLAG_HIDDEN;
        }
    }
}

void AlignAngelTowerGarrOnStage(Actor& actor, i32 base_x, i32 base_y, i32 base_z) noexcept {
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
}

struct FieldBossClaimTracker {
    std::array<const u8*, kBattleEnemySlotCount> records{};
    std::array<i32, kBattleEnemySlotCount> actor_indices{};
    usize count = 0u;
};

[[nodiscard]] bool TryStageDynamicFieldBoss(u32 encounter_id, u8 slot, u8 scroll_dir, i32 target_idx, i32 dir_dx,
                                            i32 dir_dy, const BossStageAnchor& anchor,
                                            FieldBossClaimTracker& claims) noexcept {
    const bool angel_tower_garr = IsAngelTowerGarrEncounter(encounter_id);
    if (const i32 field_idx = FindNearestAuthenticFieldBossActor(
            g_Game.members[0].pos.x.fixed, g_Game.members[0].pos.y.fixed, dir_dx, dir_dy, encounter_id);
        field_idx >= 0) {
        Actor& promoted = g_Actors[field_idx];
        promoted.direction = static_cast<u8>(scroll_dir ^ 2u);
        if (angel_tower_garr) AlignAngelTowerGarrOnStage(promoted, anchor.check_x, anchor.check_y, anchor.base_z);
        FinalizeStagedBossFlags(promoted, slot, true);
        return true;
    }
    const FieldSetupSearchContext search{
        .origin_x = g_Game.members[0].pos.x.fixed,
        .origin_y = g_Game.members[0].pos.y.fixed,
        .dir_dx = dir_dx,
        .dir_dy = dir_dy,
        .encounter_id = encounter_id,
        .claimed_records = std::span<const u8* const>{claims.records.data(), claims.count},
    };
    if (u8* field_rec = FindNearestAuthenticFieldSetupRecord(search); field_rec != nullptr) {
        const s16 saved_slot = g_ScratchPad.cells.halves[0];
        auto* const saved_self = g_Self;
        auto* const saved_current = g_CurrentActor;
        g_ScratchPad.cells.halves[0] = static_cast<s16>(target_idx);
        Actor_SpawnFromRecord(field_rec);
        g_ScratchPad.cells.halves[0] = saved_slot;
        g_Self = saved_self;
        g_CurrentActor = saved_current;
        Actor& spawned = g_Actors[target_idx];
        spawned.direction = static_cast<u8>(scroll_dir ^ 2u);
        if (angel_tower_garr) AlignAngelTowerGarrOnStage(spawned, anchor.check_x, anchor.check_y, anchor.base_z);
        FinalizeStagedBossFlags(spawned, slot, true);
        if (claims.count < claims.records.size()) {
            claims.records[claims.count] = field_rec;
            claims.actor_indices[claims.count] = target_idx;
            ++claims.count;
        }
        return true;
    }
    if (claims.count > 0u) {
        CloneSharedFieldBossActor(g_Actors[claims.actor_indices[0]], g_Actors[target_idx],
                                  SharedBossCloneContext{
                                      .slot = slot,
                                      .scroll_dir = scroll_dir,
                                      .unit_dx = dir_dx / 2,
                                      .unit_dy = dir_dy / 2,
                                      .leader_x = g_Game.members[0].pos.x.fixed,
                                      .leader_y = g_Game.members[0].pos.y.fixed,
                                      .fallback_base_z = anchor.base_z,
                                  });
        return true;
    }
    return false;
}

// Stages only active ENCOUNTER_FORMATIONS slots using authentic type-7 setup records when present,
// falling back to Area_SceneSelectRecord(ENCOUNTER_ENEMIES[id].scene_id). Every staged actor is
// guaranteed a valid non-zero CLUT slot so boss palette animations never overwrite UI font CLUT 0.
void StageBossActors(u32 encounter_id, u8 scroll_dir) noexcept {
    static constexpr std::array<i32, 4> kDirDx{{2, 0, -2, 0}};
    static constexpr std::array<i32, 4> kDirDy{{0, 2, 0, -2}};
    constexpr i32 kOffStageReanchorTiles = 5;
    const usize dir = static_cast<usize>(scroll_dir & 0x3u);
    const i32 dir_dx = kDirDx[dir];
    const i32 dir_dy = kDirDy[dir];
    const i32 base_x = g_AreaCamera.scroll_x.fixed + (dir_dx << kPositionFixedShift);
    const i32 base_y = g_AreaCamera.scroll_y.fixed + (dir_dy << kPositionFixedShift);
    const i32 base_z = g_Game.members[0].pos.z.fixed;
    BossStageAnchor stage_anchor{
        .check_x = base_x,
        .check_y = base_y,
        .reanchor_x = g_Game.members[0].pos.x.fixed + (((dir_dx / 2) * kOffStageReanchorTiles) << kPositionFixedShift),
        .reanchor_y = g_Game.members[0].pos.y.fixed + (((dir_dy / 2) * kOffStageReanchorTiles) << kPositionFixedShift),
        .base_z = base_z,
    };
    const u8 group = encounter_id < BATTLE_ENC_COUNT ? s_BattleEncounters[encounter_id].enemy_group : 0u;
    const EncounterFormation* form = group < 8u ? &ENCOUNTER_FORMATIONS[group] : nullptr;
    const bool angel_tower_garr = IsAngelTowerGarrEncounter(encounter_id);
    if (angel_tower_garr) HideAngelTowerCutsceneDragon();
    FieldBossClaimTracker field_claims{};

    for (u8 slot = 0u; slot < kBattleEnemySlotCount; ++slot) {
        if (form != nullptr && form->enemies[slot] == 0xFFu) continue;
        i32 target_idx = -1;
        if (TryReuseExistingBossSlot(slot, stage_anchor, target_idx)) continue;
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
            FinalizeStagedBossFlags(spawned, slot, false);
            FreezeAndAnchorBossActor(spawned, stage_anchor);
            continue;
        }

        const u16 enemy_scene_id = (form != nullptr && form->enemies[slot] != 0xFFu)
                                       ? ENCOUNTER_ENEMIES[form->enemies[slot]].scene_id
                                       : 0xFFFFu;
        if (enemy_scene_id == 0xFFFFu && TryStageDynamicFieldBoss(encounter_id, slot, scroll_dir, target_idx, dir_dx,
                                                                  dir_dy, stage_anchor, field_claims)) {
            continue;
        }

        Actor* const target = &g_Actors[target_idx];
        const i32 spread = static_cast<i32>(slot) - 1;
        const i32 pos_x = base_x + ((dir_dy != 0 ? spread : 0) << kPositionFixedShift);
        const i32 pos_y = base_y + ((dir_dx != 0 ? spread : 0) << kPositionFixedShift);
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

struct SandboxFormationSlot {
    u16 encounter_id = 0u;
    u8 slot = 0u;
    i32 x_fixed = 0;
    i32 y_fixed = 0;
};

// Sandbox-only formation placements for bosses whose retail pre-battle cutscene walks the battlers
// into place (e.g. battle_30.c emerging the Mt. Zublo lava serpents). Authored Z is kept as is.
constexpr std::array<SandboxFormationSlot, 5> kSandboxFormationSlots{{
    {30u, 0u, 0x428000, 0x1D8000}, // lava serpent, slot 0, in the pool (z = -256 kept)
    {30u, 1u, 0x458000, 0x186000}, // lava serpent, slot 1, in the pool (z = -256 kept)
    {30u, 2u, 0x466000, 0x1C8000}, // slot 2 (z = +256), between and behind the serpents
    {38u, 0u, 0x300000, 0x25C000}, // Ammonite slot 0, eased down so its idle bob clears the top edge
    {38u, 1u, 0x324000, 0x2AA000}, // Ammonite slot 1, pulled up onto the deck
}};

void ApplySandboxFormation(u32 encounter_id) noexcept {
    for (const SandboxFormationSlot& place : kSandboxFormationSlots) {
        if (place.encounter_id != encounter_id) continue;
        for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
            Actor& actor = g_Actors[i];
            if ((actor.header.flags & ACTOR_FLAG_IN_USE) == 0u || actor.vars[3] != kBattleEntryType ||
                actor.fish_row != place.slot) {
                continue;
            }
            actor.pos.x.fixed = place.x_fixed;
            actor.pos.y.fixed = place.y_fixed;
            actor.walk_dest_x = place.x_fixed;
            actor.walk_dest_y = place.y_fixed;
            break;
        }
    }
}

struct SandboxFramingTarget {
    u16 encounter_id = 0u;
    i32 camera_x_fixed = 0;
    i32 camera_y_fixed = 0;
};

// Sandbox-only camera targets for the formations above. They take precedence over the retail
// pre-entry targets in kBossHomeAreas, which stay decomp-exact.
constexpr std::array<SandboxFramingTarget, 2> kSandboxFramingTargets{{
    {30u, 0x470000, 0x1B0000}, // frames both lava serpents, slot 2, and the party in one view
    {38u, 0x30E000, 0x26C000}, // frames all four Ammonites with headroom above the top cap
}};
static_assert(std::ranges::is_sorted(kSandboxFramingTargets, {}, &SandboxFramingTarget::encounter_id));

[[nodiscard]] const SandboxFramingTarget* FindSandboxFramingTarget(u32 encounter_id) noexcept {
    const auto it =
        std::ranges::lower_bound(kSandboxFramingTargets, encounter_id, {}, &SandboxFramingTarget::encounter_id);
    if (it == kSandboxFramingTargets.end() || it->encounter_id != encounter_id) return nullptr;
    return &*it;
}

// Positions the sandbox pre-entry battle camera for BATTLE_OPT_KEEP_CAMERA bosses without
// altering native enc_def.options, g_AreaCamera.angle = (-682, 0, 512), or canonical Q16.16
// trigger origins. Uses sandbox framing targets first, then retail scenario camera targets, preserves
// verified-clean bosses (#4 Torast, #19 Garr, #24 Angler), otherwise shifts partway from origin
// toward the visible staged boss group centroid, and applies signed g_AreaCameraOffsetY after
// Area_InitMapRenderer() (never writing angle.vz).
void FrameSandboxBattleCamera(u32 encounter_id, u8 scroll_dir, const EncounterOrigin& origin) noexcept {
    if (encounter_id >= BATTLE_ENC_COUNT) return;
    const BossHomeArea* const home = FindBossHomeArea(encounter_id);
    if (home != nullptr && home->preserve_camera) return;
    if ((s_BattleEncounters[encounter_id].options & BATTLE_OPT_KEEP_CAMERA) == 0u) return;

    i32 target_x = origin.x_fixed;
    i32 target_y = origin.y_fixed;
    if (const SandboxFramingTarget* framing = FindSandboxFramingTarget(encounter_id); framing != nullptr) {
        target_x = framing->camera_x_fixed;
        target_y = framing->camera_y_fixed;
    } else if (home != nullptr && home->camera_x_fixed != 0 && home->camera_y_fixed != 0) {
        target_x = home->camera_x_fixed;
        target_y = home->camera_y_fixed;
    } else {
        constexpr i32 kMaxVisibleRadiusFixed = 12 << kPositionFixedShift;
        constexpr i32 kMaxCameraShiftFixed = 9 << (kPositionFixedShift - 1); // 4.5 tiles
        i64 sum_x = 0;
        i64 sum_y = 0;
        i32 count = 0;
        for (i32 i = 0; i < kBattleActorPoolLimit; ++i) {
            const Actor& actor = g_Actors[i];
            if ((actor.header.flags & ACTOR_FLAG_IN_USE) == 0u || (actor.header.flags & ACTOR_FLAG_HIDDEN) != 0u) {
                continue;
            }
            if (actor.vars[3] != kBattleEntryType || actor.range_54.table == nullptr) continue;
            const i32 dist =
                std::abs(actor.pos.x.fixed - origin.x_fixed) + std::abs(actor.pos.y.fixed - origin.y_fixed);
            if (dist > kMaxVisibleRadiusFixed) continue;
            sum_x += actor.pos.x.fixed;
            sum_y += actor.pos.y.fixed;
            ++count;
        }
        if (count > 0) {
            const i32 centroid_x = static_cast<i32>(sum_x / count);
            const i32 centroid_y = static_cast<i32>(sum_y / count);
            const i32 shift_x =
                std::clamp<i32>(static_cast<i32>((static_cast<i64>(centroid_x - origin.x_fixed) * 55) / 100),
                                -kMaxCameraShiftFixed, kMaxCameraShiftFixed);
            const i32 shift_y =
                std::clamp<i32>(static_cast<i32>((static_cast<i64>(centroid_y - origin.y_fixed) * 55) / 100),
                                -kMaxCameraShiftFixed, kMaxCameraShiftFixed);
            target_x = origin.x_fixed + shift_x;
            target_y = origin.y_fixed + shift_y;
        } else {
            static constexpr std::array<i32, 4> kHalfStepX{{2, 0, -2, 0}};
            static constexpr std::array<i32, 4> kHalfStepY{{0, 2, 0, -2}};
            const usize dir = static_cast<usize>(scroll_dir & 0x3u);
            target_x = origin.x_fixed + (kHalfStepX[dir] << kPositionFixedShift);
            target_y = origin.y_fixed + (kHalfStepY[dir] << kPositionFixedShift);
        }
    }

    g_AreaScrollTargetX = target_x;
    g_AreaScrollTargetY = target_y;
    Area_InitMapRenderer();
    if (home != nullptr && home->camera_offset_y != 0) {
        constexpr i16 kMinSandboxCameraOffsetY = -88;
        constexpr i16 kMaxSandboxCameraOffsetY = 88;
        g_AreaCameraOffsetY =
            std::clamp<i16>(home->camera_offset_y, kMinSandboxCameraOffsetY, kMaxSandboxCameraOffsetY);
    }
}

void SyncSandboxLeaderAndCamera(const EncounterOrigin& origin) noexcept {
    const i32 leader_diff_x = std::abs(g_Game.members[0].pos.x.fixed - origin.x_fixed);
    const i32 leader_diff_y = std::abs(g_Game.members[0].pos.y.fixed - origin.y_fixed);
    if (leader_diff_x > (3 << kPositionFixedShift) || leader_diff_y > (3 << kPositionFixedShift)) {
        g_Game.members[0].pos.x.fixed = origin.x_fixed;
        g_Game.members[0].pos.y.fixed = origin.y_fixed;
        const s16 ground_z = Area_HeightSample(origin.x_fixed, origin.y_fixed);
        if (ground_z != 0) g_Game.members[0].pos.z.fixed = static_cast<i32>(ground_z) << kPositionFixedShift;
        g_AreaScrollTargetX = origin.x_fixed;
        g_AreaScrollTargetY = origin.y_fixed;
        Area_InitMapRenderer();
        return;
    }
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
        const EncounterOrigin origin = ResolveEncounterOrigin(encounter_id, true);
        SyncSandboxLeaderAndCamera(origin);
        StageBossActors(encounter_id, scroll_dir);
        ApplySandboxFormation(encounter_id);
        FreezeFieldCutsceneActors();
        FrameSandboxBattleCamera(encounter_id, scroll_dir, origin);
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

BossCameraDefaults BossCameraDefaultsForEncounter(u32 encounter_id) noexcept {
    const BossHomeArea* entry = FindBossHomeArea(encounter_id);
    if (entry == nullptr) return {};
    return BossCameraDefaults{
        .camera_x_fixed = entry->camera_x_fixed,
        .camera_y_fixed = entry->camera_y_fixed,
        .camera_offset_y = entry->camera_offset_y,
        .preserve_camera = entry->preserve_camera,
    };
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
