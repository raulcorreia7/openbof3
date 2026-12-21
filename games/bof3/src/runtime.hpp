#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "area/area_renderer.hpp"
#include "camera/camera.hpp"
#include "menu/config_window.hpp"
#include "menu/name_entry.hpp"
#include "menu/start_screen.hpp"
#include "sys/fade.hpp"
#include "sys/flags.hpp"
#include "sys/input.hpp"
#include "title/title_screen.hpp"

namespace bof3 {
using namespace engine::types;
using engine::core::Str;

enum class GameMode : u8 {
    Title = 0,
    StartMenu,
    NameEntry,
    Config,
    Field,
};

// Root EnTT ctx() runtime owning all live BOF3 state across module reloads (zero mutable globals).
class Runtime {
public:
    explicit Runtime(engine::sim::HostBridge& host) : host_(host) {}

    void bind_render(engine::sim::EventBus& bus) {
        render_subscription_ = bus.connect<engine::sim::RenderExtractEvent, &Runtime::on_render_extract>(*this);
    }
    void start(bool is_reload);
    void suspend();
    void tick(f64 dt);
    void render() const;
    void on_render_extract(const engine::sim::RenderExtractEvent& event) const;

    [[nodiscard]] GameMode mode() const noexcept { return mode_; }
    [[nodiscard]] u32 area_index() const noexcept { return area_index_; }
    [[nodiscard]] u32 scene_id() const noexcept { return scene_id_; }
    [[nodiscard]] u32 scene_step() const noexcept { return scene_step_; }
    [[nodiscard]] const Str& hero_name() const noexcept { return hero_name_; }
    [[nodiscard]] const FieldCamera& camera() const noexcept { return camera_; }
    [[nodiscard]] const GameOptions& options() const noexcept { return options_; }

private:
    void enter_new_game(const GameContent& content);
    [[nodiscard]] const FieldMap* current_area(const GameContent& content) const noexcept;
    [[nodiscard]] static u32 find_area_index(const GameContent& content, engine::core::StrView area_id) noexcept;

    engine::sim::HostBridge& host_;
    engine::sim::EventSubscription render_subscription_;
    GameMode mode_ = GameMode::Title;
    TitleScreen title_{};
    StartScreen start_screen_{};
    NameEntry name_entry_{};
    ConfigWindow config_window_{};

    GameOptions options_{};
    InputRepeat input_repeat_{};
    FlagStore flags_{};
    FieldStory story_{};
    FadeState fade_{};
    FieldCamera camera_{};

    Str hero_name_{"Ryu"};
    u32 area_index_ = 0u;
    u32 scene_id_ = 0u;
    u32 scene_step_ = 0u;
    u64 tick_count_ = 0u;
    u64 reload_count_ = 0u;
    f64 sim_seconds_ = 0.0;
};

} // namespace bof3
