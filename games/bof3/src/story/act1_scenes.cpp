#include "story/act1_scenes.hpp"

#include <array>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr u32 kFlagBankScena00 = 0u;
constexpr u32 kFlagBankScena01 = 1u;

SceneGraph MakeDaunaMineWhelpScene() {
    SceneGraph g{};
    g.id = "scena00.dauna_mine_whelp"_id;
    g.chapter = 0u;
    g.entry_node = 0u;
    g.nodes = {
        {
            .id = 0u,
            .kind = SceneNodeKind::SetMode,
            .next = 1u,
            .target_mode = GameMode::Cutscene,
            .label = "mine_blast_enter"_id,
        },
        {
            .id = 1u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 2u,
            .area_index = kAreaDaunaMineWhelp,
            .position = {99.0f, 12.0f},
            .facing = 3u,
            .label = "enter_whelp_chamber"_id,
        },
        {
            .id = 2u,
            .kind = SceneNodeKind::CameraCut,
            .next = 3u,
            .camera_yaw_deg = 45,
            .camera_preset = CameraPreset::Close,
            .label = "whelp_awakening_camera"_id,
        },
        {
            .id = 3u,
            .kind = SceneNodeKind::Music,
            .next = 4u,
            .music_track = 2u,
            .label = "mine_theme"_id,
        },
        {
            .id = 4u,
            .kind = SceneNodeKind::Dialogue,
            .next = 5u,
            .area_index = kAreaDaunaMineWhelp,
            .message_index = 1u,
            .label = "whelp_tremor_line"_id,
            .speaker_id = "miner"_id,
        },
        {
            .id = 5u,
            .kind = SceneNodeKind::Fade,
            .next = 6u,
            .duration_sec = 0.5f,
            .fade_out = true,
            .label = "whelp_burst_whiteout"_id,
        },
        {
            .id = 6u,
            .kind = SceneNodeKind::SetFlag,
            .next = 7u,
            .flag_bank = kFlagBankScena00,
            .flag_bit = 1u,
            .label = "flag_whelp_awakened"_id,
        },
        {
            .id = 7u,
            .kind = SceneNodeKind::Fade,
            .next = 8u,
            .duration_sec = 0.5f,
            .fade_out = false,
            .label = "whelp_fade_in"_id,
        },
        {
            .id = 8u,
            .kind = SceneNodeKind::ScriptedBattle,
            .next = 9u,
            .area_index = kAreaDaunaMineWhelp,
            .encounter_slot = 0u,
            .label = "battle_gary_and_mogu"_id,
        },
        {
            .id = 9u,
            .kind = SceneNodeKind::SetupParty,
            .next = 10u,
            .party_preset = 6u,
            .label = "whelp_free_party"_id,
        },
        {
            .id = 10u,
            .kind = SceneNodeKind::SetMode,
            .next = 11u,
            .target_mode = GameMode::Field,
            .label = "mine_escape_control"_id,
        },
        {
            .id = 11u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 12u,
            .area_index = kAreaDaunaMineWorker,
            .position = {52.0f, 67.0f},
            .facing = 3u,
            .label = "enter_worker_shaft"_id,
        },
        {
            .id = 12u,
            .kind = SceneNodeKind::ScriptedBattle,
            .next = 13u,
            .area_index = kAreaDaunaMineWorker,
            .encounter_slot = 1u,
            .label = "battle_miners_escape"_id,
        },
        {
            .id = 13u,
            .kind = SceneNodeKind::Dialogue,
            .next = 14u,
            .area_index = kAreaDaunaMineWorker,
            .message_index = 2u,
            .label = "train_capture_line"_id,
            .speaker_id = "foreman"_id,
        },
        {
            .id = 14u,
            .kind = SceneNodeKind::SetFlag,
            .next = 15u,
            .flag_bank = kFlagBankScena00,
            .flag_bit = 6u,
            .label = "flag_train_captured"_id,
        },
        {
            .id = 15u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 16u,
            .area_index = kAreaTitleIntroTrain,
            .position = {4.0f, 36.0f},
            .facing = 1u,
            .label = "board_railcar_cage"_id,
        },
        {
            .id = 16u,
            .kind = SceneNodeKind::CageSequence,
            .next = 17u,
            .label = "cage_escape_rocking"_id,
        },
        {
            .id = 17u,
            .kind = SceneNodeKind::SetFlag,
            .next = 18u,
            .flag_bank = kFlagBankScena00,
            .flag_bit = 7u,
            .label = "flag_cage_escaped"_id,
        },
        {
            .id = 18u,
            .kind = SceneNodeKind::Fade,
            .next = 19u,
            .duration_sec = 0.5f,
            .fade_out = true,
            .label = "fade_to_cedar_woods"_id,
        },
        {
            .id = 19u,
            .kind = SceneNodeKind::Complete,
            .label = "scena00_complete"_id,
        },
    };
    return g;
}

SceneGraph MakeCedarWoodsCabinScene() {
    SceneGraph g{};
    g.id = "scena01.cedar_woods_cabin"_id;
    g.chapter = 1u;
    g.entry_node = 0u;
    g.nodes = {
        {
            .id = 0u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 1u,
            .area_index = kAreaCedarWoodsRyuFound,
            .position = {71.0f, 29.0f},
            .facing = 5u,
            .label = "rei_finds_ryu_at_tree"_id,
        },
        {
            .id = 1u,
            .kind = SceneNodeKind::Dialogue,
            .next = 2u,
            .area_index = kAreaCedarWoodsRyuFound,
            .message_index = 0u,
            .label = "rei_discovery_line"_id,
            .speaker_id = "rei"_id,
        },
        {
            .id = 2u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 3u,
            .area_index = kAreaCedarWoodsHouse,
            .position = {48.0f, 1.0f},
            .facing = 7u,
            .label = "enter_cedar_cabin"_id,
        },
        {
            .id = 3u,
            .kind = SceneNodeKind::CameraCut,
            .next = 4u,
            .camera_yaw_deg = 45,
            .camera_preset = CameraPreset::Standard,
            .label = "cabin_bedside_cut"_id,
        },
        {
            .id = 4u,
            .kind = SceneNodeKind::MoveActor,
            .next = 5u,
            .position = {82.0f, 35.0f},
            .facing = 5u,
            .label = "place_ryu_bedside"_id,
            .actor_slug = "ryu"_id,
        },
        {
            .id = 5u,
            .kind = SceneNodeKind::Fade,
            .next = 6u,
            .duration_sec = 0.4f,
            .fade_out = true,
            .label = "dream_beam_flash_out"_id,
        },
        {
            .id = 6u,
            .kind = SceneNodeKind::Fade,
            .next = 7u,
            .duration_sec = 0.4f,
            .fade_out = false,
            .label = "morning_fade_in"_id,
        },
        {
            .id = 7u,
            .kind = SceneNodeKind::Dialogue,
            .next = 8u,
            .area_index = kAreaCedarWoodsHouse,
            .message_index = 4u,
            .label = "cabin_morning_line"_id,
            .speaker_id = "teepo"_id,
        },
        {
            .id = 8u,
            .kind = SceneNodeKind::SetupParty,
            .next = 9u,
            .party_preset = 2u,
            .label = "assemble_rei_teepo_ryu"_id,
        },
        {
            .id = 9u,
            .kind = SceneNodeKind::SetFlag,
            .next = 10u,
            .flag_bank = kFlagBankScena01,
            .flag_bit = 16u,
            .label = "flag_cabin_wake_done"_id,
        },
        {
            .id = 10u,
            .kind = SceneNodeKind::SetMode,
            .next = 11u,
            .target_mode = GameMode::Field,
            .label = "return_to_field"_id,
        },
        {
            .id = 11u,
            .kind = SceneNodeKind::Complete,
            .label = "cabin_arc_complete"_id,
        },
    };
    return g;
}

SceneGraph MakeCedarMcNeilArcScene() {
    SceneGraph g{};
    g.id = "scena01.mcneil_and_plate"_id;
    g.chapter = 1u;
    g.entry_node = 0u;
    g.nodes = {
        {
            .id = 0u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 1u,
            .area_index = kAreaCedarWoodsBunyanBeforeNue,
            .position = {50.0f, 22.0f},
            .facing = 7u,
            .label = "approach_bunyan_hut"_id,
        },
        {
            .id = 1u,
            .kind = SceneNodeKind::BranchFlag,
            .branch_true = 3u,
            .branch_false = 2u,
            .required_leader_id = 4, // Rei
            .label = "check_rei_leads_lockpick"_id,
        },
        {
            .id = 2u,
            .kind = SceneNodeKind::Dialogue,
            .next = 1u,
            .area_index = kAreaCedarWoodsBunyanBeforeNue,
            .message_index = 7u,
            .label = "hut_locked_prompt"_id,
            .speaker_id = "ryu"_id,
        },
        {
            .id = 3u,
            .kind = SceneNodeKind::Dialogue,
            .next = 4u,
            .area_index = kAreaCedarWoodsBunyanBeforeNue,
            .message_index = 8u,
            .label = "rei_pick_lock_line"_id,
            .speaker_id = "rei"_id,
        },
        {
            .id = 4u,
            .kind = SceneNodeKind::SetFlag,
            .next = 5u,
            .flag_bank = kFlagBankScena01,
            .flag_bit = 4u,
            .label = "flag_bunyan_plate_earned"_id,
        },
        {
            .id = 5u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 6u,
            .area_index = kAreaMcNeilBeforeNue,
            .position = {2.0f, 20.0f},
            .facing = 3u,
            .label = "enter_mcneil_approach"_id,
        },
        {
            .id = 6u,
            .kind = SceneNodeKind::Dialogue,
            .next = 7u,
            .area_index = kAreaMcNeilBeforeNue,
            .message_index = 32u,
            .label = "mcneil_nue_warning"_id,
            .speaker_id = "villager"_id,
        },
        {
            .id = 7u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 8u,
            .area_index = kAreaMountGlaus,
            .position = {15.0f, 40.0f},
            .facing = 3u,
            .label = "enter_mount_glaus"_id,
        },
        {
            .id = 8u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 9u,
            .area_index = kAreaNueCave,
            .position = {84.0f, 10.0f},
            .facing = 5u,
            .label = "enter_nue_cave"_id,
        },
        {
            .id = 9u,
            .kind = SceneNodeKind::ScriptedBattle,
            .next = 10u,
            .area_index = kAreaNueCave,
            .encounter_slot = 0u,
            .label = "battle_nue"_id,
        },
        {
            .id = 10u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 11u,
            .area_index = kAreaMcNeil,
            .position = {21.0f, 19.0f},
            .facing = 1u,
            .label = "return_to_mcneil"_id,
        },
        {
            .id = 11u,
            .kind = SceneNodeKind::SetFlag,
            .next = 12u,
            .flag_bank = kFlagBankScena01,
            .flag_bit = 58u,
            .label = "flag_mcneil_cleared"_id,
        },
        {
            .id = 12u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 13u,
            .area_index = kAreaFarm,
            .position = {8.0f, 83.0f},
            .facing = 1u,
            .label = "farm_departure"_id,
        },
        {
            .id = 13u,
            .kind = SceneNodeKind::AreaWarp,
            .next = 14u,
            .area_index = kAreaMcNeilManorArea,
            .position = {54.0f, 80.0f},
            .facing = 7u,
            .label = "enter_mcneil_manor_area"_id,
        },
        {
            .id = 14u,
            .kind = SceneNodeKind::Complete,
            .label = "scena01_mcneil_complete"_id,
        },
    };
    return g;
}

} // namespace

const SceneGraph& DaunaMineWhelpScene() noexcept {
    static const SceneGraph kScene = MakeDaunaMineWhelpScene();
    return kScene;
}

const SceneGraph& CedarWoodsCabinScene() noexcept {
    static const SceneGraph kScene = MakeCedarWoodsCabinScene();
    return kScene;
}

const SceneGraph& CedarMcNeilArcScene() noexcept {
    static const SceneGraph kScene = MakeCedarMcNeilArcScene();
    return kScene;
}

Span<const SceneGraph* const> AllAct1Scenes() noexcept {
    static const auto kAll = std::to_array<const SceneGraph*>({
        &DaunaMineWhelpScene(),
        &CedarWoodsCabinScene(),
        &CedarMcNeilArcScene(),
    });
    return kAll;
}

const SceneGraph* FindAct1Scene(core::StrID scene_id) noexcept {
    for (const SceneGraph* graph : AllAct1Scenes()) {
        if (graph->id == scene_id) return graph;
    }
    return nullptr;
}

} // namespace bof3
