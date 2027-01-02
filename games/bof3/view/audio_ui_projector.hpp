#pragma once

// Pure read-only Plane 4 Audio & UI Projector.
// Maps declarative sim AudioCues / FishingAudioCues to generic sdk::AudioServiceTable
// PODs and projects const PartyState, BattleState, DialogueStepper (with live
// engine/core/i18n/ UTF-8/CJK resolution), Title, Field, Camp, Shop, WorldMap,
// Fishing, FairyVillage, Cutscene, Ending, and PhaseStack into immutable UiViewSnapshot PODs.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/field/actor_vm.hpp>
#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/sim/minigames/fishing_sim.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <bof3/sim/world/dialogue_stepper.hpp>
#include <bof3/sim/world/phase_stack.hpp>
#include <bof3/sim/world/world_navigation.hpp>
#include <bof3/view/view_policy.hpp>
#include <engine/core/i18n/catalog.hpp>

#include <array>
#include <sdk/game_api.hpp>
#include <vector>

namespace bof3::view {

enum class MusicCommandKind : u8 {
    Play = 0u,
    Stop = 1u,
    FadeOut = 2u,
};

struct ProjectedMusicCommand {
    MusicCommandKind kind = MusicCommandKind::Play;
    u64 track_id = 0u;
    f32 gain = 1.0f;
    u32 fade_ms = 0u;
    bool loop = true;
};

struct AudioProjectionResult {
    void ClearForReuse() noexcept;

    std::vector<sdk::SoundCue> sounds{};
    std::vector<ProjectedMusicCommand> music_commands{};
    u8 reverb_mode = sdk::kReverbHardware;
    u32 reverb_preset = 0u;
    u8 mix_quality = sdk::kAudioMixQualityHardware16;
    bool sfx_ducking_enabled = false;
    bool vanilla_bypass = false;
};

struct TitleUiView {
    bool active = false;
    u32 menu_cursor = 0u;
    u32 elapsed_ticks = 0u;
    bool new_game_started = false;
    std::vector<Str> menu_options{};
};

struct PartyMemberCardView {
    u32 slot = 0u;
    u32 character_id = 0u;
    Str name{};
    i64 level = 1;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 0;
    u16 status_mask = 0u;
    u32 master_id = sim_party::kNoMaster;
    bool active_in_party = false;
};

struct BattleCombatantBarView {
    u32 slot = 0u;
    u32 character_id = 0u;
    Str name{};
    bool is_party = false;
    bool is_boss = false;
    bool alive = true;
    bool is_dragon_form = false;
    u8 dragon_form_id = 0u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 0;
    u16 status_mask = 0u;
};

struct BattleUiView {
    bool active = false;
    u32 encounter_id = 0u;
    u32 round = 0u;
    u32 command_cursor = 0u;
    u32 rounds_stepped = 0u;
    u32 elapsed_ticks = 0u;
    sim_battle::BattlePhase phase = sim_battle::BattlePhase::Uninitialized;
    sim_battle::BattleOutcome outcome = sim_battle::BattleOutcome::InProgress;
    sim_battle::ExTurnMode ex_turn_mode = sim_battle::ExTurnMode::None;
    i64 reward_exp = 0;
    i64 reward_zenny = 0;
    std::vector<BattleCombatantBarView> party_bars{};
    std::vector<BattleCombatantBarView> enemy_bars{};
    std::vector<u32> turn_order{};
};

struct DialogueUiView {
    bool active = false;
    Str dialogue_id{};
    Str i18n_key{};
    Str visible_text{};
    Str full_page_text{};
    std::vector<Str> choices{};
    i32 selected_choice = -1;
    usize current_page = 0u;
    usize page_count = 0u;
    sim_world::DialogueStepMode mode = sim_world::DialogueStepMode::Idle;
    bool translated = false;
    bool fits_text_box = true;
    u64 catalog_revision = 0u;
};

// Shop zero falls back to the first active shop only when there is no exact match.
[[nodiscard]] const data::ShopPrototype* ResolveShopPrototype(const data::PrototypeCatalog* catalog,
                                                              u32 shop_id) noexcept;

template <class Visitor>
void VisitShopStock(const data::ShopPrototype& shop, const sim_party::PartySimulationState* party, bool sell,
                    Visitor visit) {
    if (!sell) {
        for (const auto& item : shop.stock) visit(item);
        return;
    }
    if (!party) return;
    const auto& categories = party->inventory.categories;
    for (usize i = 0; i < categories.size(); ++i)
        for (const auto& stack : categories[i])
            if (stack.count > 0 && stack.item_id) visit(data::ShopStockEntry{static_cast<u32>(i), stack.item_id});
}
inline constexpr auto kBattleCommands =
    std::to_array<StrView>({"attack", "ability", "defend", "run", "item", "gene", "examine"});

struct ShopStockItemView {
    u32 category = 0u;
    u32 item_id = 0u;
    Str name{};
    i64 buy_price = 0;
    i64 sell_price = 0;
    i64 owned_count = 0;
};

struct ShopUiView {
    bool active = false;
    u32 shop_id = 0u;
    u32 discount_percent = 0u;
    u32 selected_index = 0u;
    bool sell_mode = false;
    u32 transactions_completed = 0u;
    i64 last_zenny_delta = 0;
    u32 elapsed_ticks = 0u;
    std::vector<ShopStockItemView> stock{};
};

struct CampCommand {
    u32 slot;
    StrView label;
};

// Saves hold the original cursor slots. The visible commands share their order with navigation.
inline constexpr CampCommand kCampRest{0u, "Rest"};
inline constexpr CampCommand kCampFormation{1u, "Formation"};
inline constexpr CampCommand kCampItem{2u, "Items"};
inline constexpr CampCommand kCampSave{3u, "Save / Load"};
inline constexpr CampCommand kCampLeave{4u, "Leave"};
inline constexpr std::array kCampCommands{kCampRest, kCampFormation, kCampItem, kCampSave, kCampLeave};

struct CampUiView {
    bool active = false;
    bool rest_allowed = true;
    u32 area_id = 0u;
    u32 menu_cursor = 0u;
    u32 rest_count = 0u;
    u32 elapsed_ticks = 0u;
    usize unlocked_genes_count = 0u;
    usize known_masters_count = 0u;
};

struct WorldMapUiView {
    bool active = false;
    u32 area_id = 0u;
    u8 region_index = 0u;
    i32 cell_x = 0;
    i32 cell_y = 0;
    i32 compass_heading = 0;
    sim_world::TravelMode travel_mode = sim_world::TravelMode::OnFoot;
    u32 voyage_steps_remaining = 0u;
    u16 encounter_steps = 0u;
    u16 encounter_threshold = 0u;
    u32 steps_taken = 0u;
    u32 elapsed_ticks = 0u;
    bool last_encounter_triggered = false;
};

struct FishingUiView {
    bool active = false;
    sim_minigames::FishingPhase phase = sim_minigames::FishingPhase::Idle;
    u8 rod_index = 0u;
    u8 lure_index = 0u;
    u32 total_catches = 0u;
    u8 angler_rank = 0u;
    u64 total_score = 0u;
    i32 hooked_fish_index = -1;
};

struct FairyVillageUiView {
    bool active = false;
    u32 active_fairies = 0u;
    i64 food_stock = 0;
    u32 culture = 0u;
    u32 job_progress = 0u;
    u32 area_stage = 0u;
    usize room_count = 0u;
    u32 selected_fairy_slot = 0u;
    u32 selected_room_index = 0u;
    u32 elapsed_ticks = 0u;
};

struct CutsceneUiView {
    bool active = false;
    u8 scenario_id = 0u;
    bool sequence_active = false;
    usize sequence_cursor = 0u;
    u32 elapsed_ticks = 0u;
    u32 steps_executed = 0u;
    bool completed = false;
};

struct EndingUiView {
    bool active = false;
    u32 credits_tick = 0u;
    u32 total_credits_ticks = 300u;
    f32 scroll_progress = 0.0f;
    bool credits_complete = false;
    u16 play_hours = 0u;
    u8 play_minutes = 0u;
    u8 play_seconds = 0u;
    u32 battles_won = 0u;
};

struct UiBindingEntry {
    Str key{};
    u8 kind = sdk::kUIText;
    bool flag_val = false;
    i64 int_val = 0;
    f64 float_val = 0.0;
    Str text_val{};
};

struct UiTextCommand {
    static constexpr f32 kLineHeight = 20.0f;
    static constexpr sdk::ColorRGBA kShadowColor{0.04f, 0.04f, 0.06f, 0.85f};

    Str utf8{};
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 box_width = 0.0f;
    f32 box_height = 0.0f;
    f32 font_scale = 1.0f;
    sdk::ColorRGBA color{0.96f, 0.96f, 0.98f, 1.0f};
    u32 layer = 100u;
};

struct UiViewSnapshot {
    void ClearForReuse() noexcept;

    u64 tick = 0u;
    u32 viewport_width = 320u;
    u32 viewport_height = 240u;
    sim_world::GamePhase active_phase = sim_world::GamePhase::Title;
    Str phase_name{};
    usize phase_stack_depth = 0u;
    Str active_screen_id{};
    Str locale_tag{"en-US"};
    f32 title_safe_margin_pct = 5.0f; // SMPTE ST 2046-1 90% title safe (5% per edge)
    bool i18n_active = false;
    bool rmlui_overlay_enabled = false;
    bool document_ready = true;
    bool vanilla_bypass = false;

    i64 zenny = 0;
    usize active_party_count = 0u;
    usize unlocked_genes_count = 0u;
    std::vector<PartyMemberCardView> party_cards{};

    TitleUiView title{};
    BattleUiView battle{};
    DialogueUiView dialogue{};
    ShopUiView shop{};
    CampUiView camp{};
    WorldMapUiView world_map{};
    FishingUiView fishing{};
    FairyVillageUiView fairy_village{};
    CutsceneUiView cutscene{};
    EndingUiView ending{};

    std::vector<UiBindingEntry> bindings{};
    std::vector<UiTextCommand> text_commands{};

    [[nodiscard]] UiBindingEntry& AcquireBinding();
    [[nodiscard]] UiTextCommand& AcquireTextCommand();

    [[nodiscard]] static Span<const char* const> ManagedScreens() noexcept;
    [[nodiscard]] StrView Document() const noexcept;

private:
    std::vector<UiBindingEntry> m_consumed_bindings{};
    std::vector<UiTextCommand> m_consumed_text_commands{};
};

struct UiProjectionInput {
    u64 tick = 0u;
    Opt<u32> area_id{};
    u32 viewport_width = 1280u;
    u32 viewport_height = 720u;
    const data::PrototypeCatalog* catalog = nullptr;
    const ::core::i18n::LocalizationCatalog* i18n_catalog = nullptr;
    const sim_world::PhaseStack* phases = nullptr;
    const sim_party::PartySimulationState* party = nullptr;
    const sim_battle::BattleState* battle = nullptr;
    const sim_world::DialogueStepper* dialogue = nullptr;
    const sim_world::WorldNavState* world_nav = nullptr;
    const sim_minigames::FishingState* fishing = nullptr;
    const sim_minigames::FairyVillageState* fairy_village = nullptr;
    u32 active_shop_id = 0u;
    bool camp_rest_blocked = false;

    // Optional per-phase interactive UI telemetry (default-initialized for backward compatibility).
    u32 title_cursor = 0u;
    u32 title_elapsed_ticks = 0u;
    bool title_new_game_started = false;
    u32 camp_cursor = 0u;
    u32 camp_member{};
    u32 camp_item{};
    u32 camp_rest_count = 0u;
    u32 camp_elapsed_ticks = 0u;
    u32 shop_selected_index = 0u;
    bool shop_sell_mode = false;
    i64 shop_quantity = 1;
    i64 active_actor = -1;
    u32 battle_option{};
    i32 battle_target = -1;
    u32 shop_transactions = 0u;
    i64 shop_last_zenny_delta = 0;
    u32 shop_elapsed_ticks = 0u;
    u32 battle_command_cursor = 0u;
    u32 battle_rounds_stepped = 0u;
    u32 battle_elapsed_ticks = 0u;
    u32 world_map_steps_taken = 0u;
    u32 world_map_elapsed_ticks = 0u;
    bool world_map_last_encounter = false;
    u32 fairy_selected_slot = 0u;
    u32 fairy_selected_room = 0u;
    u32 fairy_elapsed_ticks = 0u;
    u8 cutscene_scenario_id = 0u;
    bool cutscene_sequence_active = false;
    usize cutscene_sequence_cursor = 0u;
    u32 cutscene_elapsed_ticks = 0u;
    u32 cutscene_steps_executed = 0u;
    bool cutscene_completed = false;
    u32 ending_credits_tick = 0u;
    u32 ending_total_credits_ticks = 300u;
    f32 ending_scroll_progress = 0.0f;
    bool ending_credits_complete = false;
};

class AudioUiProjector {
public:
    AudioUiProjector() = default;

    static void ProjectAudioInto(Span<const sim_field::AudioCue> field_cues,
                                 Span<const sim_minigames::FishingAudioCue> fishing_cues, sim_world::GamePhase phase,
                                 const EnhancementPolicy& policy, AudioProjectionResult& out);

    static void ProjectUiInto(const UiProjectionInput& input, const EnhancementPolicy& policy, UiViewSnapshot& ui);

    [[nodiscard]] static bool SubmitToAudio(const sdk::HostServiceTable& services,
                                            const AudioProjectionResult& audio) noexcept;

    // Load seeds the data model before the host mounts hidden documents. Extraction owns visibility.
    [[nodiscard]] bool SubmitUiBindings(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) const noexcept;
    [[nodiscard]] bool SubmitToUi(const sdk::HostServiceTable& services, const UiViewSnapshot& ui) const noexcept;

private:
    mutable const void* m_ui_host = nullptr;
    mutable const char* m_visible_screen = nullptr;
};

} // namespace bof3::view
