#include <engine/core/checked.hpp>
#include <engine/sim/mod_profile.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>

namespace bof3::scene {
namespace {

constexpr f32 kFixedScale = 65536.0f;
constexpr u32 kByteMask = 0xFFu;

void WriteFieldIntoSnapshot(const FieldScene& field, save::WorldSnapshot& snap) {
    snap.field.area_id = field.area_id;
    snap.field.area_slug = field.area_slug;
    const Vec3 pos = field.controller.Leader().position;
    snap.field.player_x_fixed = static_cast<i32>(std::llround(pos.x * kFixedScale));
    snap.field.player_y_fixed = static_cast<i32>(std::llround(pos.y * kFixedScale));
    snap.field.player_z_fixed = static_cast<i32>(std::llround(pos.z * kFixedScale));
    snap.field.player_facing = field.controller.Leader().facing;
}

void CaptureBattleSnapshot(const BattleScene& battle, save::WorldSnapshot& snap) {
    snap.battle.in_battle = true;
    snap.battle.encounter_id = battle.encounter_id;
    snap.battle.turn_number = battle.scheduler.RoundNumber();
    snap.battle.phase = static_cast<u8>(battle.scheduler.Phase());
    snap.battle.active_actor_index = static_cast<u8>(std::min<usize>(battle.active_actor_index, kByteMask));
    snap.battle.command_cursor = static_cast<u8>(battle.ring.PrimarySlot());
    snap.battle.target_cursor = static_cast<u8>(battle.ring.TargetCursor());

    u64 pending_exp = 0u;
    u64 pending_zenny = 0u;
    for (usize i = 0u; i < battle.enemies.size(); ++i) {
        const auto* actor = battle.roster.Find(battle.enemies[i]);
        if (actor == nullptr) continue;
        save::BattleEnemy se{};
        if (i < battle.enemy_defs.size()) {
            se.enemy_id = static_cast<u32>(battle.enemy_defs[i].id);
            se.name = battle.enemy_defs[i].name;
            if (battle.enemy_defs[i].xp > 0) pending_exp += static_cast<u64>(battle.enemy_defs[i].xp);
            if (battle.enemy_defs[i].money > 0) pending_zenny += static_cast<u64>(battle.enemy_defs[i].money);
        }
        se.hp = actor->vitals.hp;
        se.ap = actor->vitals.ap;
        se.alive = actor->vitals.Alive();
        se.max_hp = actor->stats.max_hp;
        se.max_ap = actor->stats.max_ap;
        se.status_mask = actor->ailments.mask;
        snap.battle.enemies.push_back(std::move(se));
    }
    snap.battle.pending_exp =
        battle.end_state.rewards.total_xp > 0 ? static_cast<u64>(battle.end_state.rewards.total_xp) : pending_exp;
    snap.battle.pending_zenny = battle.end_state.rewards.total_zenny > 0
                                    ? static_cast<u64>(battle.end_state.rewards.total_zenny)
                                    : pending_zenny;

    for (usize i = 0u; i < battle.allies.size() && i < snap.party.size(); ++i) {
        if (const auto* actor = battle.roster.Find(battle.allies[i])) {
            snap.party[i].hp = actor->vitals.hp;
            snap.party[i].ap = actor->vitals.ap;
            snap.party[i].status_mask = actor->ailments.mask | actor->condition.status_mask;
            snap.party[i].dragon_transformed = actor->active_dragon.active || actor->dragon_form.active;
            snap.party[i].dragon_form_id =
                actor->active_dragon.active ? static_cast<u32>(actor->active_dragon.form) : actor->dragon_form.form_id;
        }
    }
}

[[nodiscard]] const FieldScene* FindSuspendedFieldOnStack(const SceneStack& stack) noexcept {
    for (usize i = stack.Depth(); i > 0u; --i) {
        if (const FieldScene* field = TryGetSuspendedField(stack.At(i - 1u)); field != nullptr) {
            return field;
        }
    }
    return nullptr;
}

void CaptureSceneIntoSnapshot(const SceneVariant& scene, const SceneStack& stack, const ReturnLocation& return_loc,
                              save::WorldSnapshot& snap) {
    if (return_loc.valid) {
        snap.field.return_area_id = return_loc.area_id;
        snap.field.return_x_fixed = static_cast<i32>(std::llround(return_loc.position.x * kFixedScale));
        snap.field.return_y_fixed = static_cast<i32>(std::llround(return_loc.position.z * kFixedScale));
        snap.field.return_pending = 1u;
        snap.return_facing = return_loc.facing;
    }
    if (const auto* field = std::get_if<FieldScene>(&scene)) {
        WriteFieldIntoSnapshot(*field, snap);
        return;
    }
    if (const FieldScene* suspended = FindSuspendedFieldOnStack(stack); suspended != nullptr) {
        WriteFieldIntoSnapshot(*suspended, snap);
    } else if (return_loc.valid) {
        snap.field.area_id = return_loc.area_id;
        snap.field.area_slug = return_loc.area_slug;
        snap.field.player_x_fixed = static_cast<i32>(std::llround(return_loc.position.x * kFixedScale));
        snap.field.player_y_fixed = static_cast<i32>(std::llround(return_loc.position.y * kFixedScale));
        snap.field.player_z_fixed = static_cast<i32>(std::llround(return_loc.position.z * kFixedScale));
        snap.field.player_facing = return_loc.facing;
    }
    if (const auto* battle = std::get_if<BattleScene>(&scene)) {
        CaptureBattleSnapshot(*battle, snap);
    }
}

} // namespace

bool SceneHost::CanSaveToMemoryCard() const noexcept {
    if (m_ending_credits_active || m_fade.active) return false;
    const IScene* top = m_scene_stack.Top();
    if (top == nullptr || !top->BuiltinKind().has_value()) return false;
    switch (*top->BuiltinKind()) {
    case SceneKind::Field: {
        const auto* field = std::get_if<FieldScene>(&m_scene);
        return field != nullptr && !IsDevRoomArea(field->area_id);
    }
    case SceneKind::Camp:
    case SceneKind::WorldMap:
        return true;
    case SceneKind::Menu: {
        const FieldScene* suspended = FindSuspendedFieldOnStack(m_scene_stack);
        if (suspended != nullptr) return !IsDevRoomArea(suspended->area_id);
        return m_return_location.valid && !IsDevRoomArea(m_return_location.area_id);
    }
    case SceneKind::Title:
    case SceneKind::Battle:
    case SceneKind::Inn:
    case SceneKind::Shop:
    case SceneKind::Fishing:
    case SceneKind::FairyVillage:
    case SceneKind::Custom:
        return false;
    }
    return false;
}

save::WorldSnapshot SceneHost::CaptureSnapshot() const {
    save::WorldSnapshot snap{};
    snap.game_mode = static_cast<u8>(ActiveSceneKind());
    snap.return_mode = static_cast<u8>(SceneKind::Field);
    snap.hero_name = m_hero_name;
    snap.tick_count = m_tick_count;
    snap.save_count = m_save_count;

    m_save_slots.CaptureRetainedData(snap);
    save::CaptureFlagsAndClock(m_flags, m_play_clock, nullptr, snap);
    const auto battle_rng = m_battle_rng.SaveState();
    snap.rng = save::GameRand{
        .retail_seed = m_game_rand.RawSeed(),
        .sideband_seed = battle_rng.lcg_state,
        .rng_mode = static_cast<u8>(m_game_rand.Policy()),
        .battle_mode = static_cast<u8>(battle_rng.mode),
        .world_state = m_game_rand.SaveState().xoshiro_state,
        .battle_state = battle_rng.xoshiro_state,
    };
    snap.progression.chapter = m_chapter;
    snap.config.message_speed = static_cast<::core::i8>(m_message_speed);
    snap.config.window_style = m_window_style;
    snap.config.window_clut = m_window_clut;
    snap.config.mono_sound = m_mono_sound;
    snap.config.autorun = m_autorun;
    snap.config.controller_preset = m_controller_preset;
    snap.vm.scenario_id = m_active_scenario_id;
    snap.vm.scene_event_timer = m_scenario_state.timer;
    snap.vm.scene_step = static_cast<u8>(m_scene_step & kByteMask);
    snap.vm.scene_substep = m_scenario_state.sub_step;
    for (usize i = 0u; i < snap.vm.script_vars.size() && i < m_scenario_state.script_vars.size(); ++i) {
        snap.vm.script_vars[i] = m_scenario_state.script_vars[i];
    }
    save::CaptureInventory(m_inventory, m_content, snap);
    save::CapturePartyRoster(m_roster, snap);
    snap.minigames = m_minigame_state;
    if (const auto* fish = std::get_if<FishingScene>(&m_scene)) {
        snap.minigames.fishing = save::CaptureFishingState(fish->controller.ExportState());
    } else if (const auto* fv = std::get_if<FairyVillageScene>(&m_scene)) {
        snap.minigames.fairy_village = save::CaptureFairyVillageState(fv->controller.ExportState());
    }
    snap.progression.master_battle_streak = static_cast<u8>(std::min<u32>(snap.minigames.battles_without_rest, 255u));
    snap.progression.fairy_count =
        static_cast<::core::i8>(std::min<usize>(snap.minigames.fairy_village.roster.size(), 127u));
    snap.progression.fairy_culture = static_cast<u8>(std::min<u32>(snap.minigames.fairy_village.culture, 255u));
    CaptureSceneIntoSnapshot(m_scene, m_scene_stack, m_return_location, snap);
    return snap;
}

void SceneHost::RestoreBaseWorldState(const save::WorldSnapshot& snap) {
    m_save_slots.Resume(snap);
    m_return_location = {};
    m_fade = {};
    m_ending_credits_active = false;
    m_ending_credits_ticks = 0u;
    m_scenario_state = {};
    m_hero_name = snap.hero_name;
    m_tick_count = snap.tick_count;
    m_save_count = snap.save_count;
    m_chapter = snap.progression.chapter;
    m_message_speed = ::core::ClampTo<u8>(snap.config.message_speed, 0, 2);
    m_window_style = snap.config.window_style;
    m_window_clut = snap.config.window_clut;
    m_mono_sound = snap.config.mono_sound;
    m_autorun = snap.config.autorun;
    m_controller_preset = snap.config.controller_preset;
    m_scene_number = snap.vm.scenario_id;
    m_active_scenario_id = snap.vm.scenario_id;
    m_scene_step = snap.vm.scene_step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    m_scenario_state.scenario_id = static_cast<u8>(m_scene_number & kByteMask);
    m_scenario_state.step = static_cast<u8>(m_scene_step & kByteMask);
    m_scenario_state.sub_step = snap.vm.scene_substep;
    m_scenario_state.timer = snap.vm.scene_event_timer;
    m_scenario_state.message_busy = false;
    m_scenario_state.battle_busy = false;
    m_scenario_state.fade_busy = false;
    m_story_audio->scenario_host.actions.clear();
    for (usize i = 0u; i < m_scenario_state.script_vars.size() && i < snap.vm.script_vars.size(); ++i) {
        m_scenario_state.script_vars[i] = static_cast<u8>(static_cast<u32>(snap.vm.script_vars[i]) & kByteMask);
    }
    save::RestoreFlagsAndClock(snap, m_flags, m_play_clock, nullptr);
    SyncScenarioFlagsFromBank();
    m_game_rand.SetPolicy(bof3::core::RngPolicyFromConfig(snap.rng.rng_mode));
    m_game_rand.Reseed(snap.rng.retail_seed);
    if (snap.rng.world_state != ::core::Xoshiro256PlusPlus::State{}) {
        m_game_rand.RestoreState({m_game_rand.Policy(), snap.rng.retail_seed, snap.rng.world_state});
    }
    m_battle_rng.SetMode(bof3::core::SimRngModeFromConfig(snap.rng.battle_mode));
    m_battle_rng.Reseed(snap.rng.sideband_seed);
    if (snap.rng.battle_state != ::core::Xoshiro256PlusPlus::State{}) {
        m_battle_rng.RestoreState(
            {m_battle_rng.Mode(), static_cast<u32>(snap.rng.sideband_seed), snap.rng.battle_state});
    }
    m_play_seconds =
        static_cast<f64>(m_play_clock.play_clock.TotalTicks()) / bof3::core::PlayClock::kThirtiethsPerSecond;
    SyncAudioMix();
    save::RestoreInventory(snap, m_inventory);
    save::RestorePartyRoster(snap, m_roster, m_inventory, m_content);
    m_minigame_state = snap.minigames;
    if (m_minigame_state.unlocked_formations_mask == 0u) {
        m_minigame_state.unlocked_formations_mask = save::kInitialUnlockedFormationsMask;
    }
    auto reapply_master_mods = [&](Span<const CharacterId> ids) {
        for (const CharacterId cid : ids) {
            if (auto* ch = m_roster.Find(cid)) {
                Masters().ApplySecondaryMods(*ch);
                (void)m_roster.RecomputeStats(cid);
            }
        }
    };
    reapply_master_mods(m_roster.active_members);
    reapply_master_mods(m_roster.reserve_members);

    if (snap.field.return_pending != 0u) {
        m_return_location.area_id = static_cast<u16>(snap.field.return_area_id);
        m_return_location.area_slug = std::format("area{:03d}", snap.field.return_area_id);
        m_return_location.position = Vec3{static_cast<f32>(snap.field.return_x_fixed) / kFixedScale, 0.0f,
                                          static_cast<f32>(snap.field.return_y_fixed) / kFixedScale};
        m_return_location.facing = snap.return_facing;
        m_return_location.valid = true;
    }
    m_prev_buttons = 0u;
    m_latched_pressed = 0u;
    m_latched_repeated = 0u;
    m_repeater = {};
    EnsureDefaultParty();
}

bool SceneHost::RestoreSnapshot(const save::WorldSnapshot& snap) {
    // Current field and battle controllers take 16-bit handles. Reject unsupported
    // destinations before mutating the session instead of loading a different map.
    if (!std::in_range<u16>(snap.field.area_id) ||
        (snap.field.return_pending != 0u && !std::in_range<u16>(snap.field.return_area_id)) ||
        (snap.battle.in_battle && !std::in_range<u16>(snap.battle.encounter_id)))
        return false;
    RestoreBaseWorldState(snap);
    RestoreSnapshotScene(snap);
    return true;
}

void SceneHost::RestoreSnapshotScene(const save::WorldSnapshot& snap) {
    const auto kind = static_cast<SceneKind>(snap.game_mode);
    if (kind == SceneKind::Battle && snap.battle.in_battle) {
        std::vector<Enemy> defs{};
        defs.reserve(snap.battle.enemies.size());
        for (const auto& se : snap.battle.enemies) {
            Enemy e{};
            e.id = se.enemy_id;
            e.name = se.name;
            e.hp = static_cast<i32>(se.max_hp);
            e.ap = static_cast<u32>(std::max<i64>(0, se.max_ap));
            defs.push_back(std::move(e));
        }
        EnterBattle(static_cast<u16>(snap.battle.encounter_id), defs, false);
        if (auto* b = std::get_if<BattleScene>(&m_scene)) {
            b->scheduler.SetPhase(static_cast<battle::RoundPhase>(snap.battle.phase));
            for (usize i = 0u; i < b->enemies.size() && i < snap.battle.enemies.size(); ++i) {
                if (auto* actor = b->roster.Find(b->enemies[i])) {
                    actor->vitals.hp = snap.battle.enemies[i].hp;
                    actor->vitals.ap = snap.battle.enemies[i].ap;
                    actor->ailments.mask = snap.battle.enemies[i].status_mask;
                }
            }
        }
    } else if (kind == SceneKind::Field) {
        const Vec3 pos{static_cast<f32>(snap.field.player_x_fixed) / kFixedScale,
                       static_cast<f32>(snap.field.player_y_fixed) / kFixedScale,
                       static_cast<f32>(snap.field.player_z_fixed) / kFixedScale};
        const Str slug =
            snap.field.area_slug.empty() ? std::format("area{:03d}", snap.field.area_id) : snap.field.area_slug;
        const bool autosave = std::exchange(m_enhanced.auto_save_enabled, false);
        EnterField(static_cast<u16>(snap.field.area_id), slug, pos);
        m_enhanced.auto_save_enabled = autosave;
        if (auto* f = std::get_if<FieldScene>(&m_scene)) {
            f->controller.SetLeaderFacing(snap.field.player_facing);
        }
    } else if (kind == SceneKind::Camp) {
        EnterCamp(static_cast<u16>(snap.field.area_id));
    } else if (kind == SceneKind::Menu) {
        EnterMenu();
    } else if (kind == SceneKind::Inn) {
        EnterInn(menu::InnOffer{});
    } else {
        EnterTitle(nullptr);
    }
}

save::SaveGame SceneHost::BuildSaveGame() const {
    save::SaveGame game = CaptureSnapshot();
    game.game_mode = static_cast<u8>(SceneKind::Field);
    game.battle = {};
    if (!m_runtime.ModSaves().blobs.empty()) {
        const auto encoded = sim::EncodeModState(m_runtime.ModSaves(), {});
        game.mod_state_bytes.resize(encoded.size());
        std::memcpy(game.mod_state_bytes.data(), encoded.data(), encoded.size());
    }
    return game;
}

bool SceneHost::ApplySaveGame(const save::SaveGame& game) {
    save::SaveGame restored = game;
    restored.game_mode = static_cast<u8>(SceneKind::Field);
    restored.battle = {};
    if (!RestoreSnapshot(restored)) return false;
    if (!game.mod_state_bytes.empty()) {
        sim::ModSaveStore decoded_saves{};
        std::vector<sim::ModSetting> decoded_settings{};
        const ByteSpan raw{reinterpret_cast<const byte*>(game.mod_state_bytes.data()), game.mod_state_bytes.size()};
        if (sim::DecodeModState(raw, decoded_saves, decoded_settings)) {
            m_runtime.ModSaves() = std::move(decoded_saves);
            if (m_story_audio->luau_host) m_story_audio->luau_host->RestoreModSaves();
        }
    } else {
        m_runtime.ModSaves().blobs.clear();
        if (m_story_audio->luau_host) m_story_audio->luau_host->RestoreModSaves();
    }
    return true;
}

namespace {

[[nodiscard]] Str SlotPath(save::MemoryCardPort port, u32 slot) {
    return std::format("saves/port{}-slot{}.obsv", std::to_underlying(port) + 1u, slot);
}

void UpdateCardPreview(std::vector<byte>& card, u32 slot, const save::SaveGame& game) {
    if (card.size() != save::kPs1MemCardSize) card = save::MakeBlankMemoryCard();
    const auto raw = save::MemoryCardFormat::ExportRawPs1Block(game);
    if (!raw) return;
    save::RetailSaveData sd{};
    std::memcpy(&sd, raw->data(), sizeof(sd));
    (void)save::WriteRetailSaveToCard(card, slot, sd, "BREATH OF FIRE III");
}

} // namespace

void SceneHost::FlushModSaves() noexcept {
    if (m_story_audio->luau_host) {
        (void)m_story_audio->luau_host->TryPersistModSaves();
    }
}

bool WriteClearSave(SceneHost& host, u32 slot) {
    if (slot == 0u) return false;
    host.FlushModSaves();
    auto game = host.BuildSaveGame();
    ++game.save_count;
    game.vm = {};
    game.vm.scenario_id = story::Id(story::Chapter::MyriaStation);
    game.progression.chapter = game.vm.scenario_id;
    game.field = {};
    game.return_facing = 0u;
    constexpr auto spawn = story::kClearSave.spawn;
    game.field.area_id = story::Id(spawn.area);
    game.field.area_slug = std::format("area{:03d}", game.field.area_id);
    game.field.player_x_fixed = spawn.cell.x << 16;
    game.field.player_z_fixed = (spawn.cell.y << 16) + (1 << 15);
    game.field.player_facing = 3u;
    game.flags.SetExtendedFlag(story::Id(story::StoryFlag::ClearSaveComplete));
    game.flags.SetExtendedFlag(story::Id(story::StoryFlag::CreditsRollComplete));
    game.flags.SetExtendedFlag(story::Id(story::StoryFlag::EndingGoodComplete));
    constexpr u32 event = story::Id(story::StoryFlag::ClearSaveComplete);
    game.flags.event_flags[event / 8u] |= 1u << (event % 8u);
    for (u32 bit = story::kClearSave.reset_flag_first; bit < story::kClearSave.reset_flag_end; ++bit) {
        game.flags.SetExtendedFlag((game.vm.scenario_id << 8u) | bit, false);
        auto& row = game.flags.scenario_rows[game.vm.scenario_id];
        row[bit / 8u] &= static_cast<u8>(~(1u << (bit % 8u)));
    }
    return host.SaveSlots().WriteFile(SlotPath(save::MemoryCardPort::Port1, slot), game).has_value();
}

// Native saves are projected into card-sized pages on demand. Imported cards
// remain visible alongside native saves on the first page of each port.
void RefreshSavedCards(const SceneHost& host, save::MemoryCardBrowser& browser, u32 offset) {
    for (auto port : {save::MemoryCardPort::Port1, save::MemoryCardPort::Port2}) {
        const auto bytes = browser.CardBytes(port);
        auto card = offset == 0u ? std::vector<byte>(bytes.begin(), bytes.end()) : save::MakeBlankMemoryCard();
        for (u32 slot = 1u; slot <= save::kPs1MemCardSlotCount; ++slot) {
            if (const auto game = host.SaveSlots().ReadFile(SlotPath(port, offset + slot))) {
                UpdateCardPreview(card, slot, *game);
            }
        }
        (void)browser.LoadCard(port, std::move(card));
    }
}

bool SceneHost::SaveToSlot(u32 slot_1_based, save::MemoryCardPort port) {
    if (!CanSaveToMemoryCard() || slot_1_based == 0u || std::to_underlying(port) >= m_memcards.size()) return false;
    if (m_story_audio->luau_host) {
        (void)m_story_audio->luau_host->TryPersistModSaves();
    }
    auto game = BuildSaveGame();
    game.save_count = m_save_count + 1u;
    if (!m_save_slots.WriteFile(SlotPath(port, slot_1_based), game)) return false;
    m_save_count = game.save_count;
    if (slot_1_based <= save::kPs1MemCardSlotCount) {
        UpdateCardPreview(m_memcards[std::to_underlying(port)], slot_1_based, game);
    }
    return true;
}

bool SceneHost::LoadFromSlot(u32 slot_1_based, save::MemoryCardPort port) {
    if (slot_1_based == 0u || std::to_underlying(port) >= m_memcards.size()) return false;
    const auto game = m_save_slots.ReadFile(SlotPath(port, slot_1_based));
    if (game) return ApplySaveGame(*game);
    if (game.error() != save::SaveError::SlotNotFound || slot_1_based > save::kPs1MemCardSlotCount) return false;
    ByteSpan card = m_memcards[std::to_underlying(port)];
    if (auto* title = std::get_if<TitleScene>(&m_scene)) card = title->overlay.MemoryCards().CardBytes(port);
    const auto imported = save::MemoryCardFormat::ImportMemoryCard(card, slot_1_based);
    return imported && ApplySaveGame(*imported);
}

} // namespace bof3::scene
