#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>
#include <openbof/sdk/host_bridge.hpp>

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
using namespace core;
using core::Str;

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
    explicit Runtime(sim::HostBridge& host) : m_host(host) {}

    void BindRender(sim::EventBus& bus) {
        m_render_subscription = bus.Connect<sim::RenderExtractEvent, &Runtime::OnRenderExtract>(*this);
    }
    void Start(bool is_reload);
    void Suspend();
    void Tick(f64 dt);
    void Render() const;
    void OnRenderExtract(const sim::RenderExtractEvent& event) const;

    [[nodiscard]] GameMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] u32 AreaIndex() const noexcept { return m_area_index; }
    [[nodiscard]] u32 SceneId() const noexcept { return m_scene_id; }
    [[nodiscard]] u32 SceneStep() const noexcept { return m_scene_step; }
    [[nodiscard]] const Str& HeroName() const noexcept { return m_hero_name; }
    [[nodiscard]] const FieldCamera& Camera() const noexcept { return m_camera; }
    [[nodiscard]] const GameOptions& Options() const noexcept { return m_options; }

private:
    void EnterNewGame(const GameContent& content);
    [[nodiscard]] const FieldMap* CurrentArea(const GameContent& content) const noexcept;
    [[nodiscard]] static u32 FindAreaIndex(const GameContent& content, core::StrView area_id) noexcept;

    sim::HostBridge& m_host;
    sim::EventSubscription m_render_subscription;
    GameMode m_mode = GameMode::Title;
    TitleScreen m_title{};
    StartScreen m_start_screen{};
    NameEntry m_name_entry{};
    ConfigWindow m_config_window{};

    GameOptions m_options{};
    InputRepeat m_input_repeat{};
    FlagStore m_flags{};
    FieldStory m_story{};
    FadeState m_fade{};
    FieldCamera m_camera{};

    Str m_hero_name{"Ryu"};
    u32 m_area_index = 0u;
    u32 m_scene_id = 0u;
    u32 m_scene_step = 0u;
    u64 m_tick_count = 0u;
    u64 m_reload_count = 0u;
    f64 m_sim_seconds = 0.0;
};

} // namespace bof3
