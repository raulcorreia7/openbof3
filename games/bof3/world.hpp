#pragma once

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/schema/field_story.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/types.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/world.hpp>
#include <openbof/contract.hpp>

#include <ankerl/unordered_dense.h>
#include <memory>
#include <vector>

namespace bof3 {

using namespace core;

inline constexpr u32 kDaunaMineAreaIndex = 24u;
inline constexpr f32 kDefaultCameraYawDeg = 45.0f;

struct SessionConfig {
    u8 message_speed = 1u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    bool mono_sound = false;
    bool autorun = false;
    u8 controller_preset = 0u;
    bool vanilla_caps = false;
    bool widescreen = true;
    u8 audio_profile = 0u;
    u8 ui_theme = 1u;
    u8 rng_mode = 0u;
    bool dragon_trials = false;
    bool hd_lighting = false;
    f32 enemy_hp_scale = 1.0f;
    f32 xp_scale = 1.0f;
    f32 encounter_rate_scale = 1.0f;
    systems::PartyChangeMode party_change = systems::PartyChangeMode::AnywhereJoined;
};

struct ReturnPoint {
    u32 area_index = kDaunaMineAreaIndex;
    Vec2 position{12.0f, 12.0f};
};

struct FrameInput {
    u32 held_mask = 0u;
    u32 pressed_mask = 0u;
    u32 repeated_mask = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    u32 width = 1280u;
    u32 height = 720u;
};

class AreaCache {
public:
    [[nodiscard]] const FieldMap* Find(u32 area_index) const noexcept;
    [[nodiscard]] const FieldMap* GetOrLoad(const GameContent& content, u32 area_index, Str* error = nullptr);
    void PrefetchNeighbors(const GameContent& content, u32 area_index);
    void Clear() noexcept { m_loaded.clear(); }
    [[nodiscard]] usize LoadedCount() const noexcept { return m_loaded.size(); }

private:
    ankerl::unordered_dense::map<u32, FieldMap> m_loaded;
};

struct SessionState {
    GameMode mode = GameMode::Title;
    GameMode return_mode = GameMode::Field;
    Str hero_name{"Ryu"};
    u64 tick_count = 0u;
    f64 play_seconds = 0.0;
    u32 current_area_index = kDaunaMineAreaIndex;
    Str current_area_id{"area024"};
    u32 chapter = 0u;
    u32 chapter_step = 0u;
    u32 chapter_substep = 0u;
    u32 scene = 5u;
    u32 step = 0u;
    u32 title_state = 0u;
    u8 scene_mode = 0u;
    u8 cell_type = 0u;
    i8 scene_record = 0;
    bool scene_script_active = false;
    bool camera_look_or_shop = false;
    f32 camera_yaw_deg = kDefaultCameraYawDeg;
    u64 camera_cut_epoch = 0u;
    u32 geometry_count = 0u;
    u32 model_count = 0u;
    u64 save_count = 0u;
    u64 reload_count = 0u;
    bool menu_editing = false;
    Vec3 player_position{0.0f};
    ReturnPoint return_point{};
    FieldStory story{};
    SessionConfig config{};
    Str status_banner{};
};

struct GameContext {
    const GameContent* content = nullptr;
    std::shared_ptr<GameContent> cooked_content{};
    const openbof::HostServiceTable* services = nullptr;
    SessionState session{};
    bof3::AreaCache areas{};
    FrameInput input{};
    systems::PartyRoster party{};
    systems::Inventory inventory{};
    std::vector<u64> flags{};
    u64 rng_state = 0xB0F3'2026'0001ULL;
    entt::entity leader = entt::null;
};

class Game {
public:
    struct ScreenState;

    Game();
    ~Game();
    Game(const Game&) = delete;
    Game& operator=(const Game&) = delete;

    [[nodiscard]] bool Load(const openbof::HostServiceTable* services, bool reload);
    void Quiesce(const openbof::HostServiceTable* services, bool reload) noexcept;
    void Unload(const openbof::HostServiceTable* services, bool reload) noexcept;
    void Tick(const openbof::HostServiceTable* services, f64 dt);
    void RenderExtract(const openbof::HostServiceTable* services, f64 alpha);
    [[nodiscard]] usize Serialize(std::vector<byte>& out) const;
    [[nodiscard]] bool Deserialize(ByteSpan data);

    [[nodiscard]] sim::SimWorld& World() noexcept { return m_world; }
    [[nodiscard]] const sim::SimWorld& World() const noexcept { return m_world; }
    [[nodiscard]] GameContext& Context() noexcept;
    [[nodiscard]] const GameContext& Context() const noexcept;

private:
    void RegisterSystems();
    void TransitionMode(GameMode next);
    void StepInput(f64 dt);
    void StepPreSim(f64 dt);
    void StepSim(f64 dt);
    void StepPostSim(f64 dt);
    void StepCleanup(f64 dt);
    void StepAudio(f64 dt);
    void EmitHud(const openbof::HostServiceTable* services);

    sim::SimWorld m_world;
    std::unique_ptr<ScreenState> m_screens;
    u32 m_repeat_held_mask = 0u;
    u32 m_repeat_timer = 0u;
    bool m_initialized = false;
};

} // namespace bof3
