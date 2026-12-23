#pragma once

#include <bof3/world.hpp>

#include "area/area_presenter.hpp"
#include "audio/sound_engine.hpp"
#include "battle/battle_scene.hpp"
#include "camera/orbit_camera.hpp"
#include "camp/camp_scene.hpp"
#include "dialogue/dialogue_box.hpp"
#include "fairy_village/fairy_village.hpp"
#include "field/field_simulation.hpp"
#include "fishing/fishing_game.hpp"
#include "inn/inn_service.hpp"
#include "menu/field_menu.hpp"
#include "menu/window_chrome.hpp"
#include "party/party_field.hpp"
#include "save/save_system.hpp"
#include "scripting/luau_runtime.hpp"
#include "shop/shop_screen.hpp"
#include "story/act1_scenes.hpp"
#include "story/childhood/childhood_chapters.hpp"
#include "story/early_adult/early_adult_chapters.hpp"
#include "story/late_adult/late_adult_chapters.hpp"
#include "story/scene_runner.hpp"
#include "title/opening_flow.hpp"
#include "ui/enhanced_overlay.hpp"
#include "ui/hud_bridge.hpp"
#include "world_map/world_map.hpp"

#include <entt/signal/dispatcher.hpp>
#include <limits>
#include <vector>

namespace bof3 {

struct Game::ScreenState {
    OpeningFlow opening{};
    OrbitCamera orbit_camera{};
    FieldState field{};
    AreaPresenter area_presenter{};
    SceneRunner scene_runner{};
    story::childhood::ChildhoodChapters childhood{};
    story::childhood::ChapterState childhood_state{};
    story::early_adult::EarlyAdultOps early_adult_ops{};
    story::late_adult::LateAdultProgress late_adult{};
    domain::scenario::Cursor scenario_cursor{};
    domain::scenario::ScriptVars scenario_vars{};
    io::SaveArchive save_archive{};
    std::unique_ptr<scripting::LuauRuntime> luau{};
    BattleScene battle{};
    DialogueBox dialogue{};
    FieldMenu menu{};
    ShopScreen shop{};
    InnService inn{};
    CampScene camp{};
    WorldMap world_map{};
    fishing::FishingGame fishing{};
    fairy_village::FairyVillage fairy_village{};
    audio::SoundEngine sound{};
    ui::HudBridge hud{};
    ui::EnhancedOverlay overlay{};
    AudioCueRing audio_cues{};
    entt::dispatcher menu_bus{};

    sim::RenderFrameOutput scratch{};
    ChromeDrawBuffer chrome{};
    CampMeshBatch camp_batch{};
    WorldMapRenderBatch world_batch{};
    fishing::FishingRenderBatch fishing_batch{};
    fairy_village::FairyRenderBatch fairy_batch{};
    std::vector<openbof::Quad2D> quads{};
    std::vector<openbof::Triangle2D> tris{};
    std::vector<openbof::Label2D> labels{};
    std::vector<openbof::SpriteDraw> sprites{};
    ankerl::unordered_dense::map<u64, u64> uploaded_image_stamps{};
    sim::ConnectionGroup subscriptions{};
    usize present_geometry_count = 0u;
    usize present_model_count = 0u;
    bool overlay_prev_open = false;
    bool story_script_active = false;
    u8 story_game_request = 0u;
    u8 story_area_draw_flags = domain::scenario::kAreaDrawAll;
    u8 story_prev_selection = domain::scenario::kSlotNone;
    u8 story_entry_mode = domain::scenario::kSlotNone;
    u8 story_request_type = domain::scenario::kSlotNone;
    u16 story_game_flags = 0u;
    i32 story_party_preset = 0;
    f32 active_fade_alpha = 0.0f;
    u32 last_field_music_score = std::numeric_limits<u32>::max();
};

} // namespace bof3
