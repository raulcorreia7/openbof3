#pragma once

// [bof3:story.scenarios] Data-driven story chapter contract (SCENA00..SCENA19),
// fluent ScenarioHost / ScenarioAction builders, declarative beats, ending credits, and NG+ carryover.
// Source: bof3-decomp src/overlays/scenario/scena00/00/ .. scena19/00/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace bof3::story {

using ::core::f32;
using ::core::i16;
using ::core::i32;
using ::core::i8;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kChildhoodScenarioCount = 6u;
inline constexpr usize kAdultScenarioCount = 12u;
inline constexpr usize kScenarioScriptVarCount = 4u;
inline constexpr u8 kTriggerFacingAny = 8u;
inline constexpr u32 kAnyCharId = 0xFFFFFFFFu;
inline constexpr u32 kSceneFxOrthoLayerBackdrop = 18u;
inline constexpr u32 kSceneFxOrthoLayerFront = 20u;
inline constexpr u32 kSceneFxOrthoLayerUi = 22u;

// Canonical story character IDs matching the active PartyRoster mapping.
struct StoryCharIds {
    u32 ryu = 0u;
    u32 nina = 1u;
    u32 rei = 2u;
    u32 teepo = 3u;
    u32 momo = 4u;
    u32 peco = 5u;
    u32 garr = 6u;
};
inline constexpr StoryCharIds kStoryChar{};

// Retail item categories and IDs referenced by scenario progression triggers.
struct StoryItemIds {
    u16 cat_item = 0u;
    u16 cat_vital = 4u;
    u16 plate = 34u;
    u16 shaly_seed = 35u;
    u16 vinegar = 36u;
    u16 mackerel = 77u;
    u16 part_a = 78u;
    u16 part_b = 79u;
    u16 part_c = 80u;
    u16 part_d = 81u;
    u16 part_e = 82u;
    u16 part_f = 83u;
    u16 part_g = 84u;
    u16 part_h = 85u;
    u16 horseradish = 86u;
    u16 vital_memo = 9u;
    u16 vital_card_key_a = 12u;
};
inline constexpr StoryItemIds kStoryItem{};

// Retail area IDs not yet exposed in bof3/story/ids.hpp.
struct StoryAreaIds {
    Area dauna_mine_adult = static_cast<Area>(1u);
    Area mount_glaus = static_cast<Area>(23u);
    Area mikba_checkpoint = static_cast<Area>(43u);
    Area junk_town = static_cast<Area>(58u);
    Area garr_deis_scene = static_cast<Area>(66u);
    Area cafe = static_cast<Area>(68u);
    Area steel_beach = static_cast<Area>(75u);
    Area angel_tower_outside = static_cast<Area>(82u);
    Area deis_room = static_cast<Area>(98u);
    Area legendary_mariner_hut = static_cast<Area>(101u);
    Area tidal_caves_outside = static_cast<Area>(105u);
};
inline constexpr StoryAreaIds kStoryArea{};

// Retail boss/encounter IDs matching boss001..boss055 registry IDs.
struct StoryEncounterIds {
    Encounter nue_mount_glaus = static_cast<Encounter>(2u);
    Encounter operator_boss = static_cast<Encounter>(7u);
    Encounter rocky = static_cast<Encounter>(14u);
    Encounter pooch = static_cast<Encounter>(15u);
    Encounter bully_trio = static_cast<Encounter>(23u);
    Encounter guardian = static_cast<Encounter>(33u);
    Encounter mikba = static_cast<Encounter>(34u);
    Encounter gaist = static_cast<Encounter>(35u);
    Encounter angler = static_cast<Encounter>(36u);
    Encounter elder = static_cast<Encounter>(37u);
    Encounter ammonite = static_cast<Encounter>(38u);
    Encounter huge_slug = static_cast<Encounter>(40u);
    Encounter sample_4 = static_cast<Encounter>(42u);
    Encounter manmo = static_cast<Encounter>(49u);
    Encounter elder_archmage = static_cast<Encounter>(50u);
    Encounter chimera = static_cast<Encounter>(51u);
    Encounter teepo = static_cast<Encounter>(52u);
    Encounter dragon_lord = static_cast<Encounter>(54u);
    Encounter myria = static_cast<Encounter>(55u);
};
inline constexpr StoryEncounterIds kStoryEncounter{};

// Extended scenario flags for bosses, arcs, and cutscenes not yet enumerated in StoryFlag.
struct StoryFlagExt {
    StoryFlag dauna_operator_defeated = static_cast<StoryFlag>(0x0005u);
    StoryFlag cedar_bunyan_plate_delivered = static_cast<StoryFlag>(0x0106u);
    StoryFlag cedar_nue_mount_glaus_defeated = static_cast<StoryFlag>(0x0107u);
    StoryFlag manor_rocky_defeated = static_cast<StoryFlag>(0x0206u);
    StoryFlag manor_pooch_defeated = static_cast<StoryFlag>(0x0207u);
    StoryFlag maekyss_bully_defeated = static_cast<StoryFlag>(0x0605u);
    StoryFlag adult_weretiger_guardian_defeated = static_cast<StoryFlag>(0x0804u);
    StoryFlag adult_mikba_defeated = static_cast<StoryFlag>(0x0805u);
    StoryFlag garr_flashback_cleared = static_cast<StoryFlag>(0x0A03u);
    StoryFlag deis_meeting_cleared = static_cast<StoryFlag>(0x0A04u);
    StoryFlag angel_tower_keys_unlocked = static_cast<StoryFlag>(0x0A05u);
    StoryFlag angler_defeated = static_cast<StoryFlag>(0x0A06u);
    StoryFlag dock_briefing_cleared = static_cast<StoryFlag>(0x0A07u);
    StoryFlag shisu_cafe_cleared = static_cast<StoryFlag>(0x0B03u);
    StoryFlag shisu_mariner_cleared = static_cast<StoryFlag>(0x0B04u);
    StoryFlag black_ship_switch_toggled = static_cast<StoryFlag>(0x0C03u);
    StoryFlag arwan_defeated = static_cast<StoryFlag>(0x0E03u);
    StoryFlag dragon_lord_defeated = static_cast<StoryFlag>(0x0E04u);
    StoryFlag myria_sample4_defeated = static_cast<StoryFlag>(0x0F06u);
    StoryFlag myria_archmage_defeated = static_cast<StoryFlag>(0x0F07u);
    StoryFlag myria_rei_room_visited = static_cast<StoryFlag>(0x0F08u);
    StoryFlag myria_garr_room_visited = static_cast<StoryFlag>(0x0F09u);
    StoryFlag myria_nina_room_visited = static_cast<StoryFlag>(0x0F0Au);
    StoryFlag myria_momo_room_visited = static_cast<StoryFlag>(0x0F0Bu);
    StoryFlag myria_peco_room_visited = static_cast<StoryFlag>(0x0F0Cu);
};
inline constexpr StoryFlagExt kStoryFlagExt{};

struct CreditsLayoutConfig {
    u32 visible_rows = 16u;
    u32 line_height_px = 22u;
};
inline constexpr CreditsLayoutConfig kCreditsLayout{};

struct ClearSaveConfig {
    u32 reset_flag_first = 9u;
    u32 reset_flag_end = 23u;
    Location spawn = kLocations.dragnier_surface;
};
inline constexpr ClearSaveConfig kClearSave{};

struct ScenarioState {
    u8 scenario_id = 0u;
    u8 step = 0u;
    u8 sub_step = 0u;
    u16 timer = 0u;
    u32 area_id = 0u;
    u32 party_size = 1u;
    u32 pressed_mask = 0u;
    u32 frame_count = 0u;
    bool script_active = false;
    bool fade_busy = false;
    bool message_busy = false;
    bool battle_busy = false;
    bool minigame_busy = false;
    bool xa_idle = true;
    std::array<u8, kScenarioScriptVarCount> script_vars{};
};

struct ScenarioAction {
    enum class Kind : u8 {
        None = 0,
        WarpArea,
        StartBattle,
        RequestMessage,
        FadeOut,
        FadeIn,
        PlayBgm,
        PlaySe,
        StartXa,
        SetFlag,
        SetupParty,
        SetCellPalette,
        ShakeCamera,
        AdvanceScenario,
        GiveItem,
        StartEffect,
        StopEffects,
        StartShisu,
        RequestChoice,
    };

    Kind kind = Kind::None;
    u32 area_id = 0u;
    u32 param_a = 0u;
    u32 param_b = 0u;
    u32 param_c = 0u;

    [[nodiscard]] static constexpr ScenarioAction Warp(u32 area, Cell pos) noexcept {
        return {.kind = Kind::WarpArea, .area_id = area, .param_a = pos.x, .param_b = pos.y};
    }
    [[nodiscard]] static constexpr ScenarioAction Warp(Area area, Cell pos) noexcept { return Warp(Id(area), pos); }
    [[nodiscard]] static constexpr ScenarioAction Warp(Location loc) noexcept { return Warp(loc.area, loc.cell); }

    [[nodiscard]] static constexpr ScenarioAction Battle(u32 area, u32 encounter) noexcept {
        return {.kind = Kind::StartBattle, .area_id = area, .param_a = encounter};
    }
    [[nodiscard]] static constexpr ScenarioAction Battle(Area area, Encounter encounter) noexcept {
        return Battle(Id(area), Id(encounter));
    }

    [[nodiscard]] static constexpr ScenarioAction Message(u32 area, u32 message_id) noexcept {
        return {.kind = Kind::RequestMessage, .area_id = area, .param_a = message_id};
    }
    [[nodiscard]] static constexpr ScenarioAction Message(Area area, u32 message_id) noexcept {
        return Message(Id(area), message_id);
    }

    [[nodiscard]] static constexpr ScenarioAction FadeOut() noexcept { return {.kind = Kind::FadeOut}; }
    [[nodiscard]] static constexpr ScenarioAction FadeIn() noexcept { return {.kind = Kind::FadeIn}; }

    [[nodiscard]] static constexpr ScenarioAction PlayBgm(u32 bgm) noexcept {
        return {.kind = Kind::PlayBgm, .param_a = bgm};
    }
    [[nodiscard]] static constexpr ScenarioAction PlayBgm(Bgm bgm) noexcept { return PlayBgm(Id(bgm)); }

    [[nodiscard]] static constexpr ScenarioAction PlaySfx(u32 sfx) noexcept {
        return {.kind = Kind::PlaySe, .param_a = sfx};
    }
    [[nodiscard]] static constexpr ScenarioAction PlaySfx(Sfx sfx) noexcept { return PlaySfx(Id(sfx)); }

    [[nodiscard]] static constexpr ScenarioAction PlayVoice(u32 xa_id) noexcept {
        return {.kind = Kind::StartXa, .param_a = xa_id};
    }

    [[nodiscard]] static constexpr ScenarioAction Flag(u32 flag_id, bool value = true) noexcept {
        return {.kind = Kind::SetFlag, .param_a = flag_id, .param_b = value ? 1u : 0u};
    }
    [[nodiscard]] static constexpr ScenarioAction Flag(StoryFlag flag, bool value = true) noexcept {
        return Flag(Id(flag), value);
    }

    [[nodiscard]] static constexpr ScenarioAction Party(u32 preset) noexcept {
        return {.kind = Kind::SetupParty, .param_a = preset};
    }
    [[nodiscard]] static constexpr ScenarioAction Party(PartyPreset preset) noexcept { return Party(Id(preset)); }

    [[nodiscard]] static constexpr ScenarioAction CellPalette(u32 area, Cell cell, u16 palette_id) noexcept {
        return {
            .kind = Kind::SetCellPalette, .area_id = area, .param_a = cell.x, .param_b = cell.y, .param_c = palette_id};
    }
    [[nodiscard]] static constexpr ScenarioAction CellPalette(Area area, Cell cell, u16 palette_id) noexcept {
        return CellPalette(area == Area::None ? 0u : Id(area), cell, palette_id);
    }

    [[nodiscard]] static constexpr ScenarioAction ShakeCamera(u32 intensity = 1u) noexcept {
        return {.kind = Kind::ShakeCamera, .param_a = intensity};
    }

    [[nodiscard]] static constexpr ScenarioAction Advance(u32 next_chapter) noexcept {
        return {.kind = Kind::AdvanceScenario, .param_a = next_chapter};
    }
    [[nodiscard]] static constexpr ScenarioAction Advance(Chapter next) noexcept { return Advance(Id(next)); }

    [[nodiscard]] static constexpr ScenarioAction GiveItem(u16 category, u16 item_id, u32 count = 1u) noexcept {
        return {.kind = Kind::GiveItem, .param_a = item_id, .param_b = count, .param_c = category};
    }

    [[nodiscard]] static constexpr ScenarioAction StartEffect(u8 effect_kind, u32 cx = 160u, u32 cy = 120u) noexcept {
        return {.kind = Kind::StartEffect, .param_a = effect_kind, .param_b = cx, .param_c = cy};
    }

    [[nodiscard]] static constexpr ScenarioAction StopEffects() noexcept { return {.kind = Kind::StopEffects}; }

    [[nodiscard]] static constexpr ScenarioAction StartShisu(Area area = Area::ParchShisu) noexcept {
        return {.kind = Kind::StartShisu, .area_id = Id(area)};
    }

    [[nodiscard]] static constexpr ScenarioAction Choice(Area area, u32 message_id, u32 choice_kind = 0u) noexcept {
        return {.kind = Kind::RequestChoice, .area_id = Id(area), .param_a = message_id, .param_b = choice_kind};
    }
};

// Declarative trigger entry for ProbeTriggers().
struct ScenarioTrigger {
    Area area = Area::None;
    Area alt_area = Area::None;
    Cell cell{};
    StoryFlag unless_flag = StoryFlag::None;
    u8 step = 0u;
    i32 result = 0;
};

// Rect + facing + NPC/item/flag/party trigger descriptor matching retail step/arrive/cell triggers.
struct ScenarioTriggerRect {
    Area area = Area::None;
    Area alt_area = Area::None;
    u16 x_min = 0u;
    u16 y_min = 0u;
    u16 x_max = 0u;
    u16 y_max = 0u;
    u8 facing_mask = 0u;
    u8 required_facing = kTriggerFacingAny;
    u32 required_npc_id = 0u;
    u32 required_item_id = 0u;
    u16 required_item_cat = 0u;
    u32 required_item_count = 1u;
    StoryFlag required_flag = StoryFlag::None;
    StoryFlag unless_flag = StoryFlag::None;
    u32 required_leader_id = kAnyCharId;
    u32 required_party_member_id = kAnyCharId;
    u8 step = 0u;
    u8 sub_step = 0u;
    i32 result = 0;
    bool require_interact = false;
};

struct ScenarioItemCount {
    u16 category = 0u;
    u16 item_id = 0u;
    u32 count = 0u;
};

struct ScenarioPackedTriggerBinding {
    u8 step = 0u;
    u8 sub_step = 0u;
    StoryFlag required_flag = StoryFlag::None;
    StoryFlag unless_flag = StoryFlag::None;
    bool require_interact = false;
};

struct ScenarioPackedTriggerTable {
    std::span<const u8> bytes{};
    std::span<const ScenarioPackedTriggerBinding> bindings{};
};

struct AreaCameraZoneSpec {
    i32 min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    i16 target_pitch = -682, target_yaw = 512;
    f32 target_distance = 35.15625f;
    bool lock_orbit = false;
};

enum class SceneEffectKind : u8;
struct PersistentSceneEffects;

struct ScenarioHost;
struct ScenarioProgram;

// Declarative story beat specification (used uniformly across Act 1, Childhood, and Adult chapters).
struct ScenarioBeatSpec {
    u8 step = 0u;
    Area trigger_area = Area::None;
    Area alt_trigger_area = Area::None;
    Cell trigger{};
    StoryFlag completion_flag = StoryFlag::None;
    StoryFlag secondary_flag = StoryFlag::None;
    u32 message_id = 0u;
    Encounter battle = Encounter::None;
    Area warp_area = Area::None;
    Cell warp{};
    PartyPreset party_preset = PartyPreset::None;
    u16 palette_id = 0u;
    Sfx sfx = Sfx::None;
    u32 xa_id = 0u;
    Chapter advance_to = Chapter::None;
    bool shake_camera = false;
    bool fade_out = false;
    ::core::StrID script_hook_id{};
    Bgm bgm_on_enter = Bgm::None;
    Bgm bgm_on_complete = Bgm::None;
    u32 sfx_raw_id = 0u;
    u8 scene_effect_kind = 0u;
    StoryFlag required_flag = StoryFlag::None;
    u16 required_item_cat = 0u;
    u16 required_item_id = 0u;
    u32 required_item_count = 0u;
    u16 reward_item_cat = 0u;
    u16 reward_item_id = 0u;
    u32 reward_item_count = 0u;
    u32 required_npc_id = 0u;
    u16 trigger_w = 1u;
    u16 trigger_h = 1u;
    u8 required_facing = kTriggerFacingAny;
    u8 start_sub_step = 0u;
};

struct ScenarioTableSpec {
    Chapter chapter = Chapter::DaunaMine;
    Bgm bgm = Bgm::None;
    PartyPreset initial_party = PartyPreset::None;
    std::span<const ScenarioBeatSpec> beats{};
};

struct ScenarioEffectQuad {
    f32 x0 = 0.0f, y0 = 0.0f, w = 0.0f, h = 0.0f;
    u8 r = 0u, g = 0u, b = 0u;
    PsxAbrMode abr = PsxAbrMode::HalfAlpha;
};

struct ScenarioProgram {
    u32 scenario_id = 0u;
    Str name{};
    Bgm initial_bgm = Bgm::None;
    PartyPreset initial_party = PartyPreset::None;
    std::vector<ScenarioBeatSpec> beats{};
    ::core::StrID script_hook_id{};
    void* userdata = nullptr;
    void (*on_init)(ScenarioHost& host) = nullptr;
    void (*on_frame)(ScenarioHost& host) = nullptr;
    i32 (*probe_position)(ScenarioHost& host, u16 x, u16 y) = nullptr;
    void (*dispatch_state)(ScenarioHost& host, u8 step) = nullptr;

    void Init(ScenarioHost& host) const;
    void Tick(ScenarioHost& host) const;
    [[nodiscard]] i32 Probe(ScenarioHost& host, u16 x, u16 y) const;
    void Dispatch(ScenarioHost& host, u8 step) const;
};

enum class MyriaEndingChoice : u8 {
    Undecided = 0u,
    Accept = 1u,
    Refuse = 2u,
};

struct EndingCreditsState {
    u32 line_index = 0u;
    u32 scroll_px = 0u;
    u32 total_lines = 0u;
    u32 frames_elapsed = 0u;
    bool finished = false;
};

struct NewGamePlusCarryover {
    u32 clear_count = 0u;
    u32 zenny = 0u;
    u32 unlocked_gene_mask = 0u;
    u32 unlocked_master_mask = 0u;
    bool carry_zenny = true;
    bool carry_genes = true;
    bool carry_masters = true;
};

struct NewGamePlusResult {
    u32 start_scenario_id = Id(Chapter::DaunaMine);
    u32 start_area_id = Id(Area::DaunaMineEntrance);
    u32 clear_count = 0u;
    u32 zenny = 0u;
    u32 unlocked_gene_mask = 0u;
    u32 unlocked_master_mask = 0u;
    bool clear_flag_set = false;
    std::vector<u32> cleared_flags{};
};

// --- Scene Effects (SCE10EFF, SCE15EF0..SCE15EF3) ---
// Source: bof3-decomp src/overlays/scenario/sce10eff/00/ .. sce15ef3/00/
enum class SceneEffectKind : u8 {
    None = 0u,
    BandOrbit = 1u,  // SCE10EFF: parent + 9 orbiting energy bands, glow fan, trail lines
    FanPortal = 2u,  // SCE15EF0: color fan, panels, dual beams portal sequence
    OrbPortal = 3u,  // SCE15EF1: rising/flying orb, sparks, shards, dissolve/reform, rings
    GlowScan = 4u,   // SCE15EF2: radial glow fan, scan bars, ellipse fan, red gradient
    BeamPillar = 5u, // SCE15EF3: 8-emitter sparks, rising pillar, dropping ring beam, red fade
};

inline constexpr usize kSceneBandChildCount = 9u;
inline constexpr usize kSceneScanBarCount = 8u;
inline constexpr usize kSceneSparkEmitterCount = 8u;
inline constexpr usize kSceneOrbSparkCount = 16u;
inline constexpr usize kSceneOrbShardCount = 32u;
inline constexpr usize kSceneTrailDotCap = 64u;

struct SceneEffectStepResult {
    bool finished = false;
    u32 sfx_id = 0u;
};

struct SceneScanBar {
    f32 y = 0.0f;
    f32 speed = 0.0f;
    u8 intensity = 0u;
    bool active = false;
};

struct SceneScanBarPool {
    std::array<SceneScanBar, kSceneScanBarCount> bars{};
    u8 spawn_timer = 0u;
    u8 mode = 0u;
    u32 rng_state = 0x15EF2001u;
};

struct SceneBandChildState {
    u8 part_kind = 0u;  // 0 = core band, 1 = outer orbit (r=32), 2 = inner orbit (r=24/16)
    u8 step_index = 0u; // 0 = place, 1 = grow, 2 = hold/orbit, 3 = fade
    u8 orbit_seed = 0u;
    u8 timer = 0u;
    u8 band = 0u;
    u8 ticker = 0u;
    i32 orbit_counter = 0;
    f32 proj_x = 0.0f;
    f32 proj_y = 0.0f;
    f32 proj_z = 0.0f;
    f32 screen_x = 160.0f;
    f32 screen_y = 120.0f;
    bool active = false;
};

struct SceneBandEffectState {
    u8 mode = 0u; // 0 = begin, 1 = wait_end, 2 = update
    u8 finished_children = 0u;
    f32 origin_x = 160.0f;
    f32 origin_y = 120.0f;
    f32 origin_z = 0.0f;
    u32 rng_state = 0x10EFF001u;
    std::array<SceneBandChildState, kSceneBandChildCount> children{};
};

struct SceneFanPortalState {
    u8 mode = 0u; // 0..7: Start, Grow, Hold, PanelsIn, PanelsOut, Beams, Shrink, Fade
    u8 timer = 0u;
    u8 tint_r = 0u;
    u8 tint_g = 0u;
    i16 radius = 0;
    i16 beam_amount = 0;
    f32 center_x = 160.0f;
    f32 center_y = 116.0f;
    f32 target_x = 160.0f;
    f32 target_y = 64.0f;
    bool active = false;
};

struct SceneOrbSpark {
    f32 x = 0.0f, y = 0.0f, vx = 0.0f, vy = 0.0f;
    u8 life = 0u;
    bool active = false;
};

struct SceneOrbShard {
    f32 angle = 0.0f, radius = 0.0f, scale = 0.0f;
    u8 fade = 0u;
};

struct SceneTrailDot {
    f32 x = 0.0f, y = 0.0f, vx = 0.0f, vy = 0.0f;
    u8 color = 0u;
    bool active = false;
};

struct SceneOrbPortalState {
    u8 mode = 0u, timer = 0u, fade_level = 0x80u, spark_phase = 0u;
    u8 dissolve_mode = 0u, ring_mode = 0u, ring_timer = 0u, reform_mode = 0u;
    i16 radius = 0;
    f32 pos_x = 160.0f, pos_y = 128.0f, pos_z = 128.0f;
    f32 target_x = 192.0f, target_y = 88.0f, target_z = 384.0f;
    f32 vel_x = 0.0f, vel_y = 0.0f, vel_z = 0.0f;
    f32 ring_outer_r = 0.0f, ring_inner_r = 0.0f, ring_outer_v = 0.0f, ring_inner_v = 0.0f;
    u32 rng_state = 0x15EF1001u;
    std::array<SceneOrbSpark, kSceneOrbSparkCount> sparks{};
    std::array<SceneOrbShard, kSceneOrbShardCount> shards{};
    std::array<SceneTrailDot, kSceneTrailDotCap> trail_dots{};
    bool active = false;
};

struct SceneGlowScanState {
    u8 glow_mode = 0u, glow_timer = 0u, glow_color_mask = 7u;
    i16 glow_radius = 0, ellipse_rx = 0, ellipse_ry = 0;
    u8 ellipse_mode = 0u, ellipse_timer = 0u, red_grad_mode = 0u, red_grad_timer = 0u;
    f32 center_x = 160.0f, center_y = 120.0f;
    u32 frame_count = 0u;
    SceneScanBarPool scan{};
    bool active = false;
};

struct SceneSparkEmitter {
    f32 x = 0.0f, y = 0.0f, vy = 0.0f;
    u8 life = 0u;
    bool active = false;
};

struct SceneBeamPillarState {
    u8 sparks_mode = 0u, sparks_timer = 0u, pillar_mode = 0u, pillar_timer = 0u;
    f32 pillar_z = 0.0f, beam_z = 128.0f;
    u8 beam_mode = 0u, beam_timer = 0u;
    i16 beam_radius_a = 128, beam_radius_b = 384;
    u8 red_fade_mode = 0u, red_fade_level = 0u, red_grad_mode = 0u, red_grad_timer = 0u;
    f32 center_x = 160.0f, center_y = 120.0f;
    u32 rng_state = 0x15EF3001u;
    std::array<SceneSparkEmitter, kSceneSparkEmitterCount> emitters{};
    SceneScanBarPool scan{};
    bool active = false;
};

// Per-effect initialization and frame-stepping APIs (all instance-scoped, zero mutable globals).
void InitSceneBandEffect(SceneBandEffectState& state, f32 origin_x = 160.0f, f32 origin_y = 120.0f,
                         f32 origin_z = 0.0f) noexcept;
SceneEffectStepResult StepSceneBandEffect(SceneBandEffectState& state, PsxPrimEmitter* emitter);

void InitSceneFanPortal(SceneFanPortalState& state, f32 center_x = 160.0f, f32 center_y = 116.0f) noexcept;
SceneEffectStepResult StepSceneFanPortal(SceneFanPortalState& state, PsxPrimEmitter* emitter);

void InitSceneOrbPortal(SceneOrbPortalState& state, f32 pos_x = 160.0f, f32 pos_y = 128.0f) noexcept;
SceneEffectStepResult StepSceneOrbPortal(SceneOrbPortalState& state, u8 script_var0, PsxPrimEmitter* emitter);
SceneEffectStepResult StepSceneRingPulse(SceneOrbPortalState& state, bool rewind, PsxPrimEmitter* emitter);
SceneEffectStepResult StepSceneDissolve(SceneOrbPortalState& state, PsxPrimEmitter* emitter);
SceneEffectStepResult StepSceneReform(SceneOrbPortalState& state, u8 script_var0, PsxPrimEmitter* emitter);

void InitSceneGlowScan(SceneGlowScanState& state, f32 center_x = 160.0f, f32 center_y = 120.0f) noexcept;
SceneEffectStepResult StepSceneGlowScan(SceneGlowScanState& state, u8 script_var0, PsxPrimEmitter* emitter);

void InitSceneBeamPillar(SceneBeamPillarState& state, f32 center_x = 160.0f, f32 center_y = 120.0f) noexcept;
SceneEffectStepResult StepSceneBeamPillar(SceneBeamPillarState& state, u8 script_var0, u32 draw_flags,
                                          PsxPrimEmitter* emitter);

// Stateless one-shot scene effect emission helper for declarative scenario beats.
void EmitSceneEffectPreview(SceneEffectKind kind, PsxPrimEmitter* emitter, f32 center_x = 160.0f, f32 center_y = 120.0f,
                            u32 phase_tick = 0u);

// Persistent per-host state for all 5 retail scene effect overlays, rendered on the 2D orthographic FX layer.
struct PersistentSceneEffects {
    SceneBandEffectState band{};
    SceneFanPortalState fan{};
    SceneOrbPortalState orb{};
    SceneGlowScanState glow{};
    SceneBeamPillarState beam{};
    bool band_active = false;
    bool fan_active = false;
    bool orb_active = false;
    bool orb_ring_active = false;
    bool orb_ring_rewind = false;
    bool orb_dissolve_active = false;
    bool orb_reform_active = false;
    bool glow_active = false;
    bool beam_active = false;
    u32 beam_draw_flags = 1u;
    std::vector<u32> pending_sfx{};
    std::vector<PsxPrimitive> ortho_prims{};
    std::vector<sdk::Quad2D> ortho_quads{};
    std::vector<sdk::Triangle2D> ortho_tris{};

    [[nodiscard]] bool AnyActive() const noexcept {
        return band_active || fan_active || orb_active || orb_ring_active || orb_dissolve_active || orb_reform_active ||
               glow_active || beam_active;
    }
    void Clear() noexcept;
};

void StartPersistentSceneEffect(PersistentSceneEffects& fx, SceneEffectKind kind, f32 center_x = 160.0f,
                                f32 center_y = 120.0f) noexcept;
void StepPersistentSceneEffects(PersistentSceneEffects& fx, u8 script_var0, PsxPrimEmitter* emitter);
void BuildSceneEffectOrtho2D(std::span<const PsxPrimitive> prims, std::vector<sdk::Quad2D>& out_quads,
                             std::vector<sdk::Triangle2D>& out_tris);

struct ScenarioHost {
    ScenarioState state{};
    PsxPrimEmitter* prim_emitter = nullptr;
    const ScenarioProgram* program = nullptr;
    std::vector<ScenarioAction> actions{};
    std::vector<std::pair<u32, bool>> flags{};
    u8 leader_facing = 0u;
    u32 leader_char_id = 0u;
    u32 active_npc_id = 0u;
    bool interact_pressed = false;
    bool party_setup_failed = false;
    bool interactive_minigames = false;
    std::vector<u32> party_char_ids{};
    std::vector<ScenarioItemCount> items{};
    PersistentSceneEffects effects{};

    ScenarioHost& Emit(ScenarioAction action) {
        actions.push_back(action);
        return *this;
    }
    ScenarioHost& SetFlag(u32 flag_id, bool value = true);
    ScenarioHost& Flag(StoryFlag flag, bool value = true) { return SetFlag(Id(flag), value); }
    [[nodiscard]] bool TestFlag(u32 flag_id) const noexcept;
    [[nodiscard]] bool HasFlag(StoryFlag flag) const noexcept { return TestFlag(Id(flag)); }
    ScenarioHost& SetItemCount(u16 category, u16 item_id, u32 count);
    [[nodiscard]] u32 ItemCount(u16 category, u16 item_id) const noexcept;
    ScenarioHost& GiveItem(u16 category, u16 item_id, u32 count = 1u);
    [[nodiscard]] bool HasPartyMember(u32 char_id) const noexcept;
    ScenarioHost& WarpTo(Area area, Cell pos) { return Emit(ScenarioAction::Warp(area, pos)); }
    ScenarioHost& WarpTo(Location loc) { return Emit(ScenarioAction::Warp(loc)); }
    ScenarioHost& WarpTo(u32 area_id, Cell pos) { return Emit(ScenarioAction::Warp(area_id, pos)); }
    ScenarioHost& StartBattle(Area area, Encounter encounter) { return Emit(ScenarioAction::Battle(area, encounter)); }
    ScenarioHost& StartBattle(u32 area_id, u32 encounter_id) {
        return Emit(ScenarioAction::Battle(area_id, encounter_id));
    }
    ScenarioHost& ShowMessage(Area area, u32 msg_id) { return Emit(ScenarioAction::Message(area, msg_id)); }
    ScenarioHost& ShowMessage(u32 area_id, u32 msg_id) { return Emit(ScenarioAction::Message(area_id, msg_id)); }
    ScenarioHost& FadeOut() { return Emit(ScenarioAction::FadeOut()); }
    ScenarioHost& FadeIn() { return Emit(ScenarioAction::FadeIn()); }
    ScenarioHost& PlayBgm(Bgm bgm) { return Emit(ScenarioAction::PlayBgm(bgm)); }
    ScenarioHost& PlayBgm(u32 bgm_id) { return Emit(ScenarioAction::PlayBgm(bgm_id)); }
    ScenarioHost& PlaySfx(Sfx sfx) { return Emit(ScenarioAction::PlaySfx(sfx)); }
    ScenarioHost& PlaySfx(u32 sfx_id) { return Emit(ScenarioAction::PlaySfx(sfx_id)); }
    ScenarioHost& PlayVoice(u32 xa_id) { return Emit(ScenarioAction::PlayVoice(xa_id)); }
    ScenarioHost& SetParty(PartyPreset preset) { return Emit(ScenarioAction::Party(preset)); }
    ScenarioHost& SetParty(u32 preset_id) { return Emit(ScenarioAction::Party(preset_id)); }
    ScenarioHost& ShakeCamera(u32 intensity = 1u) { return Emit(ScenarioAction::ShakeCamera(intensity)); }
    ScenarioHost& AdvanceTo(Chapter next) { return Emit(ScenarioAction::Advance(next)); }
    ScenarioHost& AdvanceTo(u32 next_id) { return Emit(ScenarioAction::Advance(next_id)); }
    bool SetupPartyOrRecover(PartyPreset preset, u8 recovery_var0);
    bool SetupPartyOrClear(PartyPreset preset);
    ScenarioHost& StartSceneEffect(SceneEffectKind kind, f32 cx = 160.0f, f32 cy = 120.0f);
    ScenarioHost& StopSceneEffects();
    ScenarioHost& StartShisu(Area area = Area::ParchShisu) { return Emit(ScenarioAction::StartShisu(area)); }
    ScenarioHost& RequestChoice(Area area, u32 msg_id, u32 choice_kind = 0u) {
        return Emit(ScenarioAction::Choice(area, msg_id, choice_kind));
    }
    ScenarioHost& PaintCell(Area area, Cell cell, u16 palette_id);
    ScenarioHost& EnterStep(u8 step, u8 sub_step = 0u) noexcept;
    template <typename StepEnum>
        requires std::is_enum_v<StepEnum>
    ScenarioHost& EnterStep(StepEnum step, u8 sub_step = 0u) noexcept {
        return EnterStep(static_cast<u8>(std::to_underlying(step)), sub_step);
    }
    ScenarioHost& FinishStep() noexcept;
    bool RunBattleStep(Area area, Encounter encounter, StoryFlag on_clear = StoryFlag::None);
    bool RunMessageStep(Area area, u32 message_id, StoryFlag on_clear = StoryFlag::None);
    [[nodiscard]] i32 ProbeTriggers(Cell pos, std::span<const ScenarioTrigger> triggers) noexcept;
    [[nodiscard]] i32 ProbeTriggerRects(Cell pos, std::span<const ScenarioTriggerRect> rects) noexcept;
    [[nodiscard]] i32 ProbeRetailPackedTriggers(std::span<const u8> packed_table, usize count, Cell pos,
                                                u8 facing) const noexcept;
};

// Shared declarative scenario runner & effect helpers.
[[nodiscard]] const ScenarioPackedTriggerTable* FindRetailPackedTriggers(u32 scenario_id) noexcept;
[[nodiscard]] std::span<const AreaCameraZoneSpec> AreaCameraZones(u32 area_id) noexcept;
void InitChapter(ScenarioHost& host, Chapter chapter, Bgm bgm, PartyPreset party = PartyPreset::None);
void InitScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table);
void DispatchScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u8 step);
[[nodiscard]] i32 ProbeScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u16 x, u16 y);
void FrameScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table);
void EmitScenarioEffectQuad(PsxPrimEmitter* emitter, const ScenarioEffectQuad& spec);
void EmitScenarioSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius);

// Ending credits & New Game+ carryover.
[[nodiscard]] bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter = nullptr);
[[nodiscard]] NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover);

// Registration APIs (per-act and unified).
void RegisterAct1ScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry);
void RegisterChildhoodScenarios(ProgramRegistry<ScenarioProgram>& registry);
void RegisterAdultScenarios(ProgramRegistry<ScenarioProgram>& registry);
void RegisterAllScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry);

// Organic chapter constructors.
[[nodiscard]] ScenarioProgram MakeDaunaMineChapter();
[[nodiscard]] ScenarioProgram MakeCedarWoodsChapter();
[[nodiscard]] ScenarioProgram MakeMcNeilManorChapter();
[[nodiscard]] ScenarioProgram MakeWyndiaChapter();
[[nodiscard]] ScenarioProgram MakeMomoTowerChapter();
[[nodiscard]] ScenarioProgram MakeContestChapter();
[[nodiscard]] ScenarioProgram MakeRhapalaChapter();
[[nodiscard]] ScenarioProgram MakeAngelTowerChapter();
[[nodiscard]] ScenarioProgram MakeAdultTimeskipChapter();
[[nodiscard]] ScenarioProgram MakeHiddenFactoryChapter();
[[nodiscard]] ScenarioProgram MakeSeaAndGuildChapter();
[[nodiscard]] ScenarioProgram MakeShisuVoyageChapter();
[[nodiscard]] ScenarioProgram MakeBlackShipChapter();
[[nodiscard]] ScenarioProgram MakeDragnierChapter();
[[nodiscard]] ScenarioProgram MakeDesertCaerXhanChapter();
[[nodiscard]] ScenarioProgram MakeMyriaStationChapter();
[[nodiscard]] ScenarioProgram MakeAdultTransitionChapter();
[[nodiscard]] ScenarioProgram MakeEndingCreditsChapter();
[[nodiscard]] ScenarioProgram MakePostGameRematchChapter();
[[nodiscard]] ScenarioProgram MakeNewGamePlusChapter();

} // namespace bof3::story
