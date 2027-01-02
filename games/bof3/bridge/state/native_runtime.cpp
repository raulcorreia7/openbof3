#include "games/bof3/bridge/state/native_runtime.hpp"

#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/memory/small_vector.hpp>

#include "compat/bus/console.h"
#include "compat/cdrom/disc.h"
#include "compat/compat_platform.hpp"
#include "games/bof3/bridge/host/port.h"
#include "gpu/gpu_tag.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <span>
#include <vector>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "battle/functions.h"
#include "battle/records.h"
#include "engine/area/map/map.h"
#include "engine/emi/loader/emi.h"
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game/character.h"
#include "game/game.h"
#include "game/state.h"
#include "gfx/prim.h"
#include "hooks/runtime.h"
#include "match/bss_aliases.h"
#include "menu/gameui.h"
#include "menu/save_data.h"
#include "native_slots.h"
#include "scenario/flags.h"
#include "scenario/state.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "sys/actor.h"
#include "sys/math.h"
#include "sys/sched.h"

#include <libgte.h>
#include <libsnd.h>

int SetupPartEndsStream(const u8* bytes, usize size, usize* offset);
int NativeIsGPUTag(const void* base, unsigned long offset);
u32* NativeEmiStepPointer(void);
void* NativeSeqStateA(void);
void* NativeSeqStateB(void);
unsigned long NativeSeqStride(void);
unsigned long NativeSeqCount(void);
}

namespace bof3::bridge {
namespace {

struct RegionIndexEntry {
    ::core::uptr begin = 0u;
    ::core::uptr end = 0u;
    u32 region_index = 0u;
};

struct NativeTables {
    std::vector<ProgramImage> images;
    std::vector<StateRegion> regions;
    std::vector<StatePointerSpan> pointers;
};

void AppendImageRegions(const NativeImage& img, std::vector<StateRegion>& regions,
                        std::vector<RegionIndexEntry>& index) {
    for (int c = 0; c < img.state_chunk_count; ++c) {
        const NativeStateChunk& chunk = img.state_chunks[c];
        for (int r = 0; r < chunk.count; ++r) {
            const NativeStateRegion& reg = chunk.regions[r];
            if (reg.ptr == nullptr || reg.size == 0ul) continue;
            const auto reg_idx = static_cast<u32>(regions.size());
            const auto size = static_cast<usize>(reg.size);
            regions.push_back(StateRegion{.ptr = reg.ptr, .size = size});
            const auto begin = reinterpret_cast<::core::uptr>(reg.ptr);
            index.push_back({.begin = begin, .end = begin + size, .region_index = reg_idx});
        }
    }
}

void AppendPointerSpan(const NativePointerSpan& span, std::span<const RegionIndexEntry> index,
                       std::vector<StatePointerSpan>& out) {
    if (span.base == nullptr || span.count == 0ul) return;
    const auto base_addr = reinterpret_cast<::core::uptr>(span.base);
    const auto it = std::ranges::upper_bound(index, base_addr, {}, &RegionIndexEntry::begin);
    if (it == index.begin()) return;
    const RegionIndexEntry& entry = *(it - 1);
    if (base_addr < entry.begin || base_addr >= entry.end) return;
    const auto region_size = static_cast<usize>(entry.end - entry.begin);
    const auto rel_base = static_cast<usize>(base_addr - entry.begin);
    const auto field_offset = static_cast<usize>(span.field_offset);
    const auto stride = static_cast<usize>(span.stride);
    const auto count = static_cast<usize>(span.count);
    if (field_offset > region_size - rel_base) return;
    const usize base_offset = rel_base + field_offset;
    if (base_offset > region_size || sizeof(::core::uptr) > region_size - base_offset) return;
    if (count > 1u && (stride == 0u || (count - 1u) > (region_size - base_offset - sizeof(::core::uptr)) / stride)) {
        return;
    }
    out.push_back(StatePointerSpan{
        .region_index = entry.region_index,
        .base_offset = static_cast<u32>(base_offset),
        .stride = static_cast<u32>(stride),
        .count = static_cast<u32>(count),
        .gpu_tag = NativeIsGPUTag(span.base, span.field_offset) != 0,
    });
}

void AppendSeqPointerSpans(std::span<const RegionIndexEntry> index, std::vector<StatePointerSpan>& out) {
    constexpr usize kSeqPointerSlots = 4u;
    const unsigned long stride = NativeSeqStride();
    const unsigned long count = NativeSeqCount();
    const std::array<void*, 2> bases = {NativeSeqStateA(), NativeSeqStateB()};
    for (void* base : bases) {
        for (usize slot = 0u; slot < kSeqPointerSlots; ++slot) {
            const NativePointerSpan span{
                .base = base,
                .count = count,
                .stride = stride,
                .field_offset = static_cast<unsigned long>(slot * sizeof(::core::uptr)),
            };
            AppendPointerSpan(span, index, out);
        }
    }
}

void AppendImagePointers(const NativeImage& img, std::span<const RegionIndexEntry> index,
                         std::vector<StatePointerSpan>& out) {
    for (int c = 0; c < img.pointer_chunk_count; ++c) {
        const NativePointerChunk& chunk = img.pointer_chunks[c];
        for (int s = 0; s < chunk.count; ++s) {
            AppendPointerSpan(chunk.spans[s], index, out);
        }
    }
}

NativeTables BuildTables() {
    native_state_capture_init();

    NativeTables t;
    std::vector<RegionIndexEntry> index;
    const std::span images(native_images, static_cast<usize>(native_image_count));
    t.images.reserve(images.size());
    for (i32 i = 0; i < native_image_count; ++i) {
        const NativeImage& img = images[static_cast<usize>(i)];
        t.images.push_back(ProgramImage{
            .name = img.id,
            .disc_id = img.disc_id,
            .load_address = static_cast<u32>(img.lo),
            .first_word = static_cast<u32>(img.module_id),
            .code_begin = static_cast<u32>(img.lo),
            .code_end = static_cast<u32>(img.hi),
            .is_resident = img.is_resident != 0,
            .emi_slot = img.emi_slot,
            .entry_slot = img.emi_entry,
            .image_index = i,
        });
        AppendImageRegions(img, t.regions, index);
    }
    std::ranges::sort(index, {}, &RegionIndexEntry::begin);
    for (const NativeImage& img : images) {
        AppendImagePointers(img, index, t.pointers);
    }
    AppendSeqPointerSpans(index, t.pointers);
    return t;
}

const NativeTables& Tables() {
    static const NativeTables s_tables = BuildTables();
    return s_tables;
}

void OnSlotActivate(const ProgramImage& image) {
    if (image.image_index >= 0) {
        native_slot_load(image.image_index);
    }
}

void OnSlotForget(const ProgramImage& image) {
    if (image.image_index >= 0) {
        native_slot_unload(image.image_index);
    }
}

void OnSlotForgetAll() {
    native_slot_reset();
}

bool RunSetupParts(u8* script, usize size, std::span<const NativeStateRegion> rest) {
    usize offset = 0u;
    if (SetupPartEndsStream(script, size, &offset) != 0) {
        Area_RunSetupRecords(script);
        return true;
    }
    // Validate before joining split regions. Streams larger than one sector spill to the heap.
    for (usize i = 0u; i < rest.size(); ++i) {
        const auto& region = rest[i];
        if (SetupPartEndsStream(static_cast<const u8*>(region.ptr), region.size, &offset) == 0) continue;

        ::core::SmallVector<u8, psx::kSectorSize> joined;
        joined.append({script, size});
        for (const auto& part : rest.first(i + 1u)) joined.append({static_cast<const u8*>(part.ptr), part.size});
        Area_RunSetupRecords(joined.data());
        return true;
    }
    return false;
}

void InvokeCallback(const LifecycleCallbacks& cb, LifecycleEvent event) noexcept {
    switch (event) {
    case LifecycleEvent::GameLoaded:
        if (cb.on_game_loaded != nullptr) cb.on_game_loaded();
        break;
    case LifecycleEvent::SessionReset:
        if (cb.on_session_reset != nullptr) cb.on_session_reset();
        break;
    case LifecycleEvent::BattleStart:
        if (cb.on_battle_start != nullptr) cb.on_battle_start();
        break;
    case LifecycleEvent::BattleEnd:
        if (cb.on_battle_end != nullptr) cb.on_battle_end();
        break;
    case LifecycleEvent::StateRestored:
        if (cb.on_state_restored != nullptr) cb.on_state_restored();
        break;
    }
}

bool IsBlockingEmiDataLoad() noexcept {
    return EMI_IsReady() == 0 && g_EmiStreamMode == 1u;
}

bool FieldLeaderIsIdle() noexcept {
    const u32 blocked = AREA_WALK_ENTRY_ACTIVE | AREA_WALK_ENTRY_PENDING | AREA_WALK_LEADER_SWITCH_ACTIVE |
                        AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION | AREA_WALK_MAP_LOADING;
    return g_Game.members[0].header.mode == 1 && g_Game.members[0].header.step == 0 &&
           (g_Game.flags & (GAME_FLAG_MENU_LOCK | GAME_FLAG_SCRIPT_ACTIVE)) == 0u &&
           (g_Game.walk_flags & blocked) == 0u &&
           (g_GameArea.request_flags & (AREA_LOAD_FLAG_WORLD_MAP | AREA_LOAD_FLAG_FISHING)) == 0u;
}

[[nodiscard]] u32 ReadRngState() noexcept {
    // ActiveConsole creates a default console on first use. Inspection must leave it unbound.
    if (!psx::HasActiveConsole()) return 0u;
    const auto& events = psx::ActiveConsole()->events;
    if (events.GetRngBackend() == psx::RngBackend::Original) return events.RandSeed();

    // The modern generator advances four words independently of the original 32-bit seed.
    auto hash = ::core::kFnv1a64OffsetBasis;
    for (const auto word : events.XoshiroState()) hash = ::core::Fnv1a64MixU64(hash, word);
    return static_cast<u32>(hash);
}

void ReadWorldEnemies(WorldState& world) noexcept {
    if (g_Battle.enemy_count > kWorldEnemyCapacity) return;
    world.is_random = BATTLE_IS_RANDOM() != 0;
    for (u32 slot = 0u; slot < g_Battle.enemy_count; ++slot) {
        const EnemyBattler* enemy = &g_BattleEnemyBattlers[slot];
        if (!enemy->header.flags || enemy->stats.max_hp == 0) continue;
        world.enemies[world.enemy_count++] = WorldEnemy{
            .slot = enemy->slot,
            .type = enemy->enemy_id.byte.type,
            .hp = static_cast<u32>(enemy->hp),
            .max_hp = static_cast<u32>(enemy->stats.max_hp),
            .status = static_cast<u32>(enemy->status),
        };
    }
}

void ReadWorldParty(WorldState& world, bool has_battle, bool live_battlers) noexcept {
    const u32 party_count = live_battlers ? g_Battle.party_count : g_Game.party_size;
    const u8* ids = g_SaveData.party.order[has_battle ? PARTY_ORDER_BATTLE : PARTY_ORDER_FIELD];
    for (u32 slot = 0u; slot < party_count && slot < kWorldPartyCapacity; ++slot) {
        const u8 id = live_battlers ? g_Game.members[slot].chr.character_id : ids[slot];
        if (id > CHAR_ID_WHELP) continue;
        const Character* member = live_battlers ? &g_Game.members[slot].chr : &g_SaveData.characters[g_CharSlot[id]];
        if (member->stats.max_hp == 0) continue;
        world.party[world.party_count++] = WorldPartyMember{
            .id = id,
            .level = member->level,
            .hp = static_cast<u32>(member->hp),
            .max_hp = static_cast<u32>(member->stats.max_hp),
            .ap = static_cast<u32>(member->ap),
            .max_ap = static_cast<u32>(member->stats.max_ap),
            .status = static_cast<u32>(member->status),
        };
    }
}

} // namespace

void OverlayRegistry::Init(std::span<const ProgramImage> catalog, SlotHooks hooks) {
    m_catalog = catalog;
    m_hooks = hooks;
    ResetImageTracking();
}

void OverlayRegistry::ResetImageTracking() {
    m_installed.clear();
    // Each image has at most one installed slot, even across repeated EMI transfers.
    m_installed.reserve(m_catalog.size());
    m_activated.assign(m_catalog.size(), false);
    m_pending_index.reset();
}

const ProgramImage* OverlayRegistry::Named(StrView name) const noexcept {
    for (const ProgramImage& img : m_catalog) {
        if (img.name != nullptr && name == img.name) return &img;
    }
    return nullptr;
}

const ProgramImage* OverlayRegistry::Find(u32 load_arg, u32 first_word) const noexcept {
    for (const ProgramImage& img : m_catalog) {
        if (img.load_address == load_arg && img.first_word == first_word) return &img;
    }
    return nullptr;
}

const ProgramImage* OverlayRegistry::FindByEmi1Based(i32 emi_slot, i32 entry_slot) const noexcept {
    if (entry_slot <= 0) return nullptr;
    const i32 entry_0 = entry_slot - 1;
    for (const ProgramImage& img : m_catalog) {
        if (img.emi_slot == emi_slot && img.entry_slot == entry_0) return &img;
    }
    return nullptr;
}

usize OverlayRegistry::ImageIndex(const ProgramImage& image) const noexcept {
    return static_cast<usize>(&image - m_catalog.data());
}

bool OverlayRegistry::WasActivated(StrView name) const noexcept {
    const auto* image = Named(name);
    return image && m_activated[ImageIndex(*image)];
}

void OverlayRegistry::Activate(const ProgramImage& image) {
    const usize idx = ImageIndex(image);
    if (std::ranges::find(m_installed, idx) == m_installed.end()) m_installed.push_back(idx);
    // Image milestones survive slot eviction until a reset or snapshot restore.
    m_activated[idx] = true;
    if (m_hooks.on_activate != nullptr) m_hooks.on_activate(image);
}

void OverlayRegistry::ForgetOverlapping(u32 start, u32 end) {
    std::erase_if(m_installed, [this, start, end](usize idx) {
        if (idx >= m_catalog.size()) return true;
        const ProgramImage& img = m_catalog[idx];
        if (!img.HasCodeRange()) return false;
        const bool overlaps = img.code_begin < end && start < img.code_end;
        if (overlaps && m_hooks.on_forget != nullptr) m_hooks.on_forget(img);
        return overlaps;
    });
}

void OverlayRegistry::ForgetAll() {
    ResetImageTracking();
    if (m_hooks.on_forget_all != nullptr) m_hooks.on_forget_all();
}

void OverlayRegistry::NotifyAfterRestore() {
    if (m_after_restore != nullptr) m_after_restore();
}

bool RuntimeLifecycleRegistry::Register(StrView name, const LifecycleCallbacks& callbacks) noexcept {
    if (name.empty()) return false;
    for (Entry& entry : m_entries) {
        if (entry.name == name) {
            entry.callbacks = callbacks;
            return true;
        }
    }
    m_entries.push_back(Entry{.name = name, .callbacks = callbacks});
    return true;
}

void RuntimeLifecycleRegistry::Unregister(StrView name) noexcept {
    std::erase_if(m_entries, [name](const Entry& entry) { return entry.name == name; });
}

void RuntimeLifecycleRegistry::Dispatch(LifecycleEvent event) const noexcept {
    for (const Entry& entry : m_entries) InvokeCallback(entry.callbacks, event);
}

void RuntimeLifecycleRegistry::Clear() noexcept {
    m_entries.clear();
}

RuntimeLifecycleRegistry& ActiveLifecycleRegistry() noexcept {
    static RuntimeLifecycleRegistry s_registry;
    return s_registry;
}

std::span<const ProgramImage> NativeProgramImages() {
    return Tables().images;
}

std::span<const StateRegion> NativeStateRegions() {
    return Tables().regions;
}

std::span<const StatePointerSpan> NativePointerSpans() {
    return Tables().pointers;
}

OverlayRegistry::SlotHooks NativeSlotHooks() {
    return {
        .on_activate = &OnSlotActivate,
        .on_forget = &OnSlotForget,
        .on_forget_all = &OnSlotForgetAll,
    };
}

u32* NativeEmiStepPtr() {
    return NativeEmiStepPointer();
}

void NativeResetAll() {
    native_state_reset_all();
}

void ResetRestoredOrderingTables() noexcept {
    // Saved primitive arenas hold raw host OT links from the capturing process; reset OT chains
    // and force both double-buffer slots to rebuild area cell packet lists immediately.
    for (u32 buf = 0u; buf < GFX_BUFFER_COUNT; ++buf) {
        for (u32 layer = 0u; layer < GFX_LAYER_COUNT; ++layer) {
            const u64 next =
                (layer > 0u) ? (psx_ot_encode_addr(reinterpret_cast<::core::uptr>(&g_GfxBuffers[buf].ot[layer - 1u])) &
                                psx::kGPUTermAddr)
                             : psx::kGPUTermAddr;
            psx::GPUStoreTag(&g_GfxBuffers[buf].ot[layer], next);
            psx::GPUStoreTag(&g_GfxLayerLinks[buf][layer], psx::kGPUTermAddr);
        }
    }
    const u8 cur_buf = g_GfxBufferIndex & 1u;
    g_GfxCurrentBuffer = &g_GfxBuffers[cur_buf];
    g_GfxPrimCursor = GFX_PRIM_BUFFER_START(cur_buf);
    for (u32 layer = 0u; layer < GFX_LAYER_COUNT; ++layer) {
        g_GfxOTHeads[layer] = &g_GfxLayerLinks[cur_buf][layer];
    }
    for (auto& row : g_AreaCellPacketLists) {
        for (auto& list : row) {
            list.head = nullptr;
            list.tail = reinterpret_cast<P_TAG*>(&list);
        }
    }
    // Guarantee Camera_Update rebuilds cell packets for both double-buffered display slots.
    g_AreaCameraRefreshCount = std::max<u8>(g_AreaCameraRefreshCount, static_cast<u8>(GFX_BUFFER_COUNT + 1u));
}

void RebuildRestoredScenePackets() noexcept {
    // Rebuilds CPU-side area cell ordering lists for the restored camera pose without advancing
    // g_FrameCount, RNG, or actor ticks so frame 0 post-restore renders full terrain immediately.
    if (g_SysThreads[0].entry != Game_UpdateMain) return;
    if (g_GameMode != GAME_MODE_FIELD) return;
    if ((g_AreaDrawFlags & AREA_DRAW_CELL_LAYERS) == 0u) return;
    if (g_GameArea.area_id == AREA_ID_DESERT_OF_DEATH_MAP) return;
    if (g_AreaMapBundle.width == 0u) return;

    SVECTOR view{};
    VECTOR trans{};
    RotMatrix(&g_AreaCameraAngle, &g_CameraMatrix);
    setVector(&view, static_cast<i16>(static_cast<u32>(g_AreaCameraX) >> 1u), static_cast<i16>(g_AreaCameraY >> 1u),
              static_cast<i16>(static_cast<u32>(g_AreaCameraHeight) >> 1u));
    ApplyMatrix(&g_CameraMatrix, &view, &trans);
    g_CameraMatrix.t[0] = trans.vx + g_AreaCameraOffsetX;
    g_CameraMatrix.t[1] = trans.vy + g_AreaCameraOffsetY;
    constexpr i32 kFieldCameraDepth = 0x1194;
    g_CameraMatrix.t[2] = trans.vz + g_AreaCameraOffsetZ + kFieldCameraDepth;
    SetRotMatrix(&g_CameraMatrix);
    SetTransMatrix(&g_CameraMatrix);
    Area_CellDrawRing();
}

::core::u64 HashNativeProgress(::core::u64 hash) noexcept {
    const auto mix_bytes = [&hash](const auto& bank) {
        hash = ::core::Fnv1a64Update(hash, std::as_bytes(std::span{bank}));
    };
    mix_bytes(g_SaveData.scene_flag_rows);
    mix_bytes(g_SaveData.scene_event_flags);
    mix_bytes(g_SaveData.chest_flags);
    mix_bytes(g_SaveData.inventory_ids);
    mix_bytes(g_SaveData.inventory_counts);
    mix_bytes(g_SaveData.vital_item_ids);
    mix_bytes(g_SaveData.ability_stock);
    mix_bytes(g_SaveData.gene_combos);
    return ::core::Fnv1a64MixU64(hash, g_SaveData.found_genes);
}

WorldState ReadWorldState() noexcept {
    WorldState world{};
    constexpr u32 kScenarioBits = std::numeric_limits<u8>::digits;
    world.scenario_id = psx::compat::SignExtend<kScenarioBits>(static_cast<u8>(g_ScenarioState.scenario_id));
    world.scenario_step = psx::compat::SignExtend<kScenarioBits>(static_cast<u8>(g_ScenarioState.step));
    world.area_id = g_GameArea.area_id;
    world.game_mode = g_GameMode;
    world.zenny = static_cast<u32>(g_SaveData.zenny);
    world.battle_count = static_cast<u32>(g_SaveData.battle_count);
    world.frame_count = g_FrameCount;
    world.rng_state = ReadRngState();
    const auto& clk = g_SaveData.play_clock;
    world.play_frames =
        ((static_cast<u32>(clk.hours) * GAME_CLOCK_MINUTES_PER_HOUR + clk.minutes) * GAME_CLOCK_SECONDS_PER_MINUTE +
         static_cast<u32>(clk.seconds)) *
            GAME_CLOCK_THIRTIETHS_PER_SECOND +
        static_cast<u32>(clk.thirtieths);
    world.pos_x = g_Game.members[0].pos.x.fixed;
    world.pos_y = g_Game.members[0].pos.y.fixed;
    world.pos_z = g_Game.members[0].pos.z.fixed;
    world.has_position = g_GameMode == GAME_MODE_FIELD;
    world.has_battle = g_GameMode == GAME_MODE_BATTLE;
    world.encounter = static_cast<u32>(g_Battle.encounter);
    world.round = static_cast<u32>(g_Battle.round);
    const bool live_battlers = world.has_battle && g_Battle.party_count > 0u;
    if (world.has_battle) ReadWorldEnemies(world);
    ReadWorldParty(world, world.has_battle, live_battlers);
    return world;
}

u16 ReadObservedArea() noexcept {
    return g_GameArea.area_id;
}

bool AcceptsFieldInput() noexcept {
    constexpr u32 kBlocked = u32{GAME_FLAG_MENU_LOCK} | u32{GAME_FLAG_SCRIPT_ACTIVE};
    constexpr u32 kBusy = u32{AREA_WALK_BUSY_ALL} | u32{AREA_WALK_MENU_ACTIVE};
    return g_SysThreads[0].entry == Game_UpdateMain && g_GameMode == GAME_MODE_FIELD &&
           (g_Game.flags & kBlocked) == 0u && (g_Game.walk_flags & kBusy) == 0u;
}

ScenePhase ReadScenePhase() noexcept {
    constexpr u16 kDevRoomAreaId = 190u;
    if (g_SysThreads[0].entry != Game_UpdateMain) return ScenePhase::BootOrFrontend;
    if (g_ScenarioState.scenario_id == SCENARIO_TITLE) return ScenePhase::AttractDemo;
    if (g_ScenarioState.scenario_id == SCENARIO_ENDING) return ScenePhase::Credits;
    switch (g_GameMode) {
    case GAME_MODE_NEW_GAME:
    case GAME_MODE_AREA_LOAD:
        return ScenePhase::Loading;
    case GAME_MODE_MENU:
    case GAME_MODE_ABILITY_MENU:
    case GAME_MODE_SHISU:
    case GAME_MODE_SHOP:
        return ScenePhase::InGameMenu;
    case GAME_MODE_FIELD:
        return g_GameArea.area_id == kDevRoomAreaId ? ScenePhase::DevRoom : ScenePhase::Gameplay;
    default:
        return ScenePhase::Gameplay;
    }
}

bool ReadIsLoadingTransition() noexcept {
    if (WINDOW_EFFECT_BUSY() || !IsBlockingEmiDataLoad()) return false;
    if (g_SysThreads[0].entry == Game_UpdateCampMenu && g_GameMode == 0) return true;
    if (g_SysThreads[0].entry != Game_UpdateMain) return false;
    const auto substate = static_cast<u32>(g_GameEntrySubstate);
    switch (g_GameMode) {
    case GAME_MODE_NEW_GAME:
    case GAME_MODE_AREA_LOAD:
        return true;
    case GAME_MODE_MENU:
    case GAME_MODE_SHOP:
    case GAME_MODE_ABILITY_MENU:
    case GAME_MODE_SHISU:
        return substate == 0u || substate == 2u;
    case GAME_MODE_BATTLE: {
        constexpr u32 kBattleLoad = 3u;
        constexpr u32 kFieldRestore = 7u;
        return (substate == kBattleLoad || substate == kFieldRestore) && g_AreaCameraMoving == 0;
    }
    default:
        return false;
    }
}

CardSaveReadiness ReadCardSaveReadiness() noexcept {
    if (g_SysThreads[0].entry != Game_UpdateMain) return CardSaveReadiness::Unavailable;
    switch (g_GameMode) {
    case GAME_MODE_BATTLE:
        return CardSaveReadiness::DeferredBattle;
    case GAME_MODE_SHOP:
        return CardSaveReadiness::DeferredShop;
    case GAME_MODE_FISHING:
        return CardSaveReadiness::DeferredMinigame;
    case GAME_MODE_MENU:
    case GAME_MODE_ABILITY_MENU:
    case GAME_MODE_SHISU:
        return CardSaveReadiness::DeferredMenu;
    case GAME_MODE_MESSAGE:
    case GAME_MODE_CAMERA_LOOK:
    case GAME_MODE_SCENE_CAMERA:
        return CardSaveReadiness::DeferredCutscene;
    case GAME_MODE_AREA_LOAD:
    case GAME_MODE_NEW_GAME:
        return CardSaveReadiness::SettleNeutral;
    case GAME_MODE_FIELD:
        break;
    default:
        return CardSaveReadiness::Unavailable;
    }
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u) return CardSaveReadiness::DeferredWorldMap;
    if ((g_GameArea.request_flags & AREA_LOAD_FLAG_FISHING) != 0u) return CardSaveReadiness::DeferredMinigame;
    const bool script_busy = (g_Game.flags & (GAME_FLAG_MENU_LOCK | GAME_FLAG_SCRIPT_ACTIVE)) != 0u ||
                             (g_ScenarioState.flags_01 & SCENARIO_STATE_SCRIPT_ACTIVE) != 0u ||
                             g_ScenarioState.step != 0 || g_SaveData.scene_event.mode != SCENE_EVENT_NONE;
    if (script_busy) return CardSaveReadiness::DeferredCutscene;
    if ((g_Game.walk_flags & AREA_WALK_MENU_ACTIVE) != 0u) return CardSaveReadiness::CloseFieldMenu;
    if (g_GameRequest != GAME_REQUEST_IDLE || WINDOW_EFFECT_BUSY() || !EMI_IsReady() || !FieldLeaderIsIdle()) {
        return CardSaveReadiness::SettleNeutral;
    }
    return CardSaveReadiness::Ready;
}

bool TryOpenCardSave() noexcept {
    if (ReadCardSaveReadiness() != CardSaveReadiness::Ready) return false;
    g_MenuFontParam = -2;
    g_ShopScreenType = 1;
    g_ShopStockParam = 0;
    g_MenuStep.step = 0;
    g_GameEntrySubstate = 0;
    g_GameMode = GAME_MODE_SHOP;
    return true;
}

} // namespace bof3::bridge

extern "C" {

constexpr unsigned kNibbleBits = 4u;
constexpr usize kSetupConditionBytes = 3u;

int SetupPartEndsStream(const u8* bytes, usize size, usize* offset) {
    while (*offset < size) {
        const u8 op = bytes[*offset];
        if (op == AREA_SETUP_CONTROL_STREAM_END) return 1;
        if (op < AREA_SETUP_CONTROL_IF) {
            *offset += s_ScriptOpcodeLengths[op >> kNibbleBits];
        } else if (op == AREA_SETUP_CONTROL_IF || op == AREA_SETUP_CONTROL_IF_NOT) {
            *offset += kSetupConditionBytes;
        } else if (op == AREA_SETUP_CONTROL_IF_CHAIN || op == AREA_SETUP_CONTROL_CHAIN_ELSE_IF ||
                   op == AREA_SETUP_CONTROL_SET_SCENARIO_ID_BYTE) {
            *offset += 2u;
        } else {
            ++(*offset);
        }
    }
    *offset -= size;
    return 0;
}

void Port_RunAreaSetupRecords(u8* cursor) {
    const auto address = reinterpret_cast<::core::uptr>(cursor);
    const auto holds_cursor = [address](const NativeStateRegion& region) {
        return address - reinterpret_cast<::core::uptr>(region.ptr) < region.size;
    };
    for (const NativeImage& image : std::span(native_images, static_cast<usize>(native_image_count))) {
        for (const NativeStateChunk& chunk :
             std::span(image.state_chunks, static_cast<usize>(image.state_chunk_count))) {
            const std::span records(chunk.regions, static_cast<usize>(chunk.count));
            const auto part = std::ranges::find_if(records, holds_cursor);
            if (part == records.end()) continue;
            const usize size = part->size - (address - reinterpret_cast<::core::uptr>(part->ptr));
            const auto next = static_cast<usize>(part - records.begin()) + 1u;
            if (!bof3::bridge::RunSetupParts(cursor, size, records.subspan(next))) {
                ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                                    std::format("area setup stream has no end: {}", image.id));
            }
            return;
        }
    }
    Area_RunSetupRecords(cursor);
}

int NativeIsGPUTag(const void* base, unsigned long offset) {
    if (base == g_AreaCellPrims) return offset == offsetof(POLY_FT4, tag) ? 1 : 0;
    if (base == g_AreaCellPacketLists) return offset == offsetof(AreaCellPacketList, head) ? 1 : 0;
    const bool layer_link = (base == g_GfxLayerLinks && offset == 0ul);
    const bool frame_tag =
        (base == g_GfxBuffers &&
         (offset == offsetof(GfxFrame, draw.dr_env.tag) ||
          (offset >= offsetof(GfxFrame, ot) && offset - offsetof(GfxFrame, ot) < sizeof(g_GfxBuffers[0].ot))));
    return (layer_link || frame_tag) ? 1 : 0;
}

u16 ObservedArea(void) {
    return bof3::bridge::ReadObservedArea();
}

int IsTitleLoad(u8 site) {
    return (site == HOOK_RESUME_FIRST_LOAD || site == HOOK_RESUME_GAME_LOAD || site == HOOK_RESUME_TITLE_LOAD) ? 1 : 0;
}

void ResumeGameLoop(void) {
    for (;;) {
        g_GameModeHandlers[g_GameMode]();
        Game_UpdateClock();
        HOOK_RESUME_SITE(HOOK_RESUME_GAME_LOOP);
        SYS_ThreadWait(1u);
    }
}

int NativeCardSaveReadiness(void) {
    return static_cast<int>(bof3::bridge::ReadCardSaveReadiness());
}

int OpenCardSaveNative(void) {
    return bof3::bridge::TryOpenCardSave() ? 1 : 0;
}

int NativeHasResumeSites(void) {
    return 1;
}

int NativeIsLoadingTransition(void) {
    return bof3::bridge::ReadIsLoadingTransition() ? 1 : 0;
}

int NativeReadScenePhase(void) {
    return static_cast<int>(bof3::bridge::ReadScenePhase());
}

u32* NativeEmiStepPointer(void) {
    return &g_EmiStep;
}

void* NativeSeqStateA(void) {
    return D_80148A50;
}

void* NativeSeqStateB(void) {
    return D_8018E268;
}

unsigned long NativeSeqStride(void) {
    return static_cast<unsigned long>(SS_SEQ_TABSIZ);
}

unsigned long NativeSeqCount(void) {
    return static_cast<unsigned long>(sizeof(D_80148A50) / SS_SEQ_TABSIZ);
}

void BattleHealthRead(u32* current, u32* maximum) {
    const auto state = bof3::bridge::ReadWorldState();
    u32 cur = 0u;
    u32 max_hp = 0u;
    for (u32 i = 0u; i < state.party_count; ++i) {
        cur += state.party[i].hp;
        max_hp += state.party[i].max_hp;
    }
    if (current != nullptr) *current = cur;
    if (maximum != nullptr) *maximum = max_hp;
}

} // extern "C"
