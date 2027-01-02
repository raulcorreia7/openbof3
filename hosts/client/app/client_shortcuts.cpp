#include <engine/client/ui/ui_viewmodel.hpp>
#include <engine/core/utf8.hpp>
#include <engine/sim/dev_command_registry.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include "client.hpp"
#include "dev_script_runner.hpp"

#include <format>
#include <iostream>
#include <limits>
#include <utility>

namespace client {
using namespace core;

namespace {
using Clock = std::chrono::steady_clock;
constexpr StrView kToolScreen = "host_tools";
constexpr auto kNoticeDuration = std::chrono::seconds(3);

void EraseLastCharacter(Str& line) {
    if (line.empty()) return;
    auto end = line.size() - 1u;
    constexpr u8 kPrefixMask = 0xc0u;
    constexpr u8 kContinuation = 0x80u;
    while (end && (static_cast<u8>(line[end]) & kPrefixMask) == kContinuation) --end;
    line.resize(end);
}
} // namespace

void Client::Notify(Str text, bool error) {
    m_tools.error = error;
    std::cerr << "HOST " << text << '\n';
    m_tools.toast = std::move(text);
    m_tools.expires = Clock::now() + kNoticeDuration;
}

void Client::QuickControls(Shortcut key) {
    switch (key) {
    case Shortcut::PreviousSlot:
    case Shortcut::NextSlot:
        if (key == Shortcut::PreviousSlot && m_session.quick_slot > 1u) --m_session.quick_slot;
        if (key == Shortcut::NextSlot && m_session.quick_slot < std::numeric_limits<u32>::max()) ++m_session.quick_slot;
        Notify(std::format("Quick slot {}", m_session.quick_slot));
        break;
    case Shortcut::ToggleTurbo:
        if (!m_sim.options.vanilla) m_session.turbo = !m_session.turbo;
        Notify(m_session.turbo ? std::format("Turbo {}x", m_present.settings.gameplay.fast_forward_speed)
                               : "Turbo off");
        break;
    case Shortcut::CycleTurbo: {
        if (m_sim.options.vanilla) return;
        auto& speed = m_present.settings.gameplay.fast_forward_speed;
        speed = speed % ui::UiSettingsController::kMaxInteractiveSpeed + 1u;
        Notify(std::format("Turbo speed {}x", speed));
        break;
    }
    case Shortcut::Fullscreen:
        if (!m_present.window.ToggleFullscreen()) Notify("Fullscreen unavailable");
        break;
    case Shortcut::Report:
        Report("Player diagnostic");
        ++m_session.shares;
        break;
    default:
        break;
    }
}

void Client::SoftReset() {
    if (!m_sim.host.RestartDynamic()) {
        Notify("Reset rejected");
        return;
    }
    sim::ApplyRuntimeCliOverrides(m_sim.host, m_sim.options, m_sim.options.preset);
    m_sim.rewind.InvalidateHistory();
    ResetFrameAfterRewind();
    m_session.paused = false;
    m_session.turbo = false;
    m_tools.page = Tools::Page::None;
    Notify("Restarted");
}

void Client::SelectStation(Shortcut key) {
    if (m_tools.page != Tools::Page::Workbench) return;
    DevScriptRunner room{DevScriptCallbacks{
        .exec_game_dev = [this](StrView line, Str& reply) { return m_sim.host.ExecDevCommand(line, reply); },
    }};
    const auto index = static_cast<usize>(key) - static_cast<usize>(Shortcut::Station1);
    auto& registry = room.Registry();
    const auto& panels = registry.Panels();
    if (index >= panels.size()) {
        Notify("No panel registered at this station");
        return;
    }
    const auto& panel = panels[index];
    const Str text = panel.id == "host_metrics" ? MetricsText(true) : registry.Execute(panel.command);
    m_tools.station = std::format("{}. {}\n{}", index + 1u, panel.title, text);
}

void Client::HandleShortcut(Shortcut action) {
    if (action >= Shortcut::Station1 && action <= Shortcut::Station9) {
        SelectStation(action);
        return;
    }
    switch (action) {
    case Shortcut::Quit:
        m_sim.bridge.request_quit = true;
        break;
    case Shortcut::Back:
        m_session.back_pending = true;
        break;
    case Shortcut::HostMenu:
        if (m_tools.page == Tools::Page::Console) ToggleConsole();
        m_tools.page = Tools::Page::None;
        if (!m_present.settings_open && !OpenSettings()) m_session.paused = true;
        break;
    case Shortcut::Radial:
        m_tools.radial = "tools-close";
        m_tools.page = m_tools.page == Tools::Page::Radial ? Tools::Page::None : Tools::Page::Radial;
        break;
    case Shortcut::Controls:
    case Shortcut::Guide:
        ShowHelp(action == Shortcut::Guide);
        break;
    case Shortcut::Metrics:
        m_tools.metrics = !m_tools.metrics;
        break;
    case Shortcut::Profiler:
        if (m_sim.options.dev_mode) m_tools.profile = !m_tools.profile;
        break;
    case Shortcut::Editor:
        if (m_sim.options.dev_mode || m_sim.options.editor) {
            HandleEditorCommand("toggle");
            Notify(std::format("Editor {}", sim::studio::PieModeName(m_sim.pie.Mode())));
        }
        break;
    case Shortcut::Reset:
        if (m_sim.options.dev_mode) SoftReset();
        break;
    default:
        QuickControls(action);
        break;
    }
}

void Client::ShowHelp(bool guide) {
    const auto page = guide ? Tools::Page::Guide : Tools::Page::Controls;
    m_tools.page = m_tools.page == page ? Tools::Page::None : page;
    if (m_present.overlay_host) SyncControlHints();
}

void Client::ToggleConsole() {
    const bool open = m_tools.page != Tools::Page::Console;
    m_tools.page = open ? Tools::Page::Console : Tools::Page::None;
    m_present.window.SetTextInputEnabled(open);
    m_sim.late_input.clear();
}

void Client::ExecuteConsoleLine() {
    if (m_tools.line.empty()) return;
    sim::DevCommandRegistry registry;
    RegisterDevCommands(registry);
    const auto reply = registry.Dispatch(m_tools.line);
    m_tools.result = reply.ok ? reply.message : reply.error;
    if (m_tools.result.empty()) m_tools.result = reply.data_json;
    m_tools.line.clear();
}

void Client::HandleConsole() {
    auto& window = m_present.window;
    if (window.PressedMask() & InputKeyDevConsole) {
        (void)window.TakeTextInput();
        (void)window.DrainPressedScancodes();
        ToggleConsole();
        return;
    }
    m_tools.line += window.TakeTextInput();
    for (const auto sc : window.DrainPressedScancodes()) {
        constexpr u32 kBackspace = 42u;
        constexpr u32 kReturn = 40u;
        constexpr u32 kKeypadEnter = 88u;
        if (sc == kBackspace) EraseLastCharacter(m_tools.line);
        if (sc == kReturn || sc == kKeypadEnter) ExecuteConsoleLine();
    }
}

bool Client::PollShortcuts() {
    auto& window = m_present.window;
    const bool console = m_tools.page == Tools::Page::Console;
    if (console && window.HasFocus())
        HandleConsole();
    else
        (void)window.DrainPressedScancodes();
    if (m_sim.bridge.rebind_action_bit || !window.HasFocus()) return false;
    for (const auto key : window.Shortcuts()) {
        if (!console || key == Shortcut::Back || key == Shortcut::Quit || key == Shortcut::HostMenu)
            HandleShortcut(key);
    }
    return console;
}

bool Client::WantsCancel() const {
    for (const auto& layer : m_present.ui_router.Stack().Entries()) {
        if (!layer.visible) continue;
        const auto* screen = m_present.screen_registry.Find(layer.id);
        if (screen && (screen->role == ui::ScreenRole::FullscreenMenu || screen->band == ui::OverlayBand::Dialogue))
            return true;
    }
    const auto& frame = m_sim.bridge.frame;
    return frame.menu_editing || EqualsIgnoreCaseAscii(frame.active_mode, "menu") ||
           EqualsIgnoreCaseAscii(frame.active_mode, "battle");
}

void Client::HandleBack(Command& cmd) {
    if (m_tools.page == Tools::Page::Console) {
        ToggleConsole();
        return;
    }
    if (m_tools.page != Tools::Page::None) {
        m_tools.page = Tools::Page::None;
        return;
    }
    if (m_present.settings_open) {
        (void)HandleHostUiAction({.action_id = "settings-back"});
        return;
    }
    if (WantsCancel()) {
        cmd.input.held_mask |= InputKeyCancel;
        cmd.input.pressed_mask |= InputKeyCancel;
    } else if (!OpenSettings()) {
        m_session.paused = !m_session.paused;
    }
}

bool Client::RouteTools(Command& cmd) {
    const auto keys = cmd.input.pressed_mask;
    if (std::exchange(m_session.back_pending, false)) HandleBack(cmd);
    if (m_tools.page != Tools::Page::None && (keys & InputKeyCancel)) {
        if (m_tools.page == Tools::Page::Console)
            ToggleConsole();
        else
            m_tools.page = Tools::Page::None;
        return true;
    }
    if (m_sim.options.dev_mode) {
        if (keys & InputKeyDevConsole) ToggleConsole();
        if (keys & InputKeyDevOverlay) m_tools.inspector = !m_tools.inspector;
        if ((keys & InputKeyMods) && !m_present.settings_open) {
            m_tools.station.clear();
            m_tools.page = m_tools.page == Tools::Page::Workbench ? Tools::Page::None : Tools::Page::Workbench;
            cmd.input = {};
        }
    }
    if (m_tools.page == Tools::Page::None) return false;
    if (!m_present.overlay_host || !m_present.overlay_host->HasDocumentLoaded(kToolScreen)) {
        if (m_tools.page == Tools::Page::Console) ToggleConsole();
        m_tools.page = Tools::Page::None;
        return false;
    }
    const auto actions = m_present.overlay_host->DrainActions();
    for (const auto& action : actions) HandleToolAction(action.action_id);
    if (actions.empty() && m_tools.page == Tools::Page::Radial) NavigateRadial(keys & ~m_present.pointer_edges);
    if (keys & (InputKeyReload | InputKeyReloadGame)) HandleHostCommands(cmd);
    return true;
}

void Client::NavigateRadial(u32 keys) {
    if (keys & InputKeyUp) m_tools.radial = "tools-guide";
    if (keys & InputKeyLeft) m_tools.radial = "tools-controls";
    if (keys & InputKeyRight) m_tools.radial = "tools-settings";
    if (keys & InputKeyDown) m_tools.radial = "tools-close";
    if (keys & InputKeyConfirm) HandleToolAction(m_tools.radial);
}

void Client::HandleToolAction(StrView id) {
    if (id == "tools-close") {
        if (m_tools.page == Tools::Page::Console)
            ToggleConsole();
        else
            m_tools.page = Tools::Page::None;
    } else if (id == "tools-settings") {
        m_tools.page = Tools::Page::None;
        (void)OpenSettings();
    } else if (id == "tools-console" && m_sim.options.dev_mode) {
        ToggleConsole();
    } else if (id == "tools-guide") {
        ShowHelp(true);
    } else if (id == "tools-controls") {
        ShowHelp(false);
    }
}

void Client::SyncTools() {
    auto& host = *m_present.overlay_host;
    const auto& frame = m_sim.bridge.frame;
    const auto page = m_tools.page;
    const auto flag = [&](StrView key, bool active) { host.SyncTypedBinding(key, ui::ViewModelValue::Bool(active)); };
    flag("tools.error", m_tools.error);
    flag("tools.open", page != Tools::Page::None);
    flag("tools.wheel", page == Tools::Page::Radial);
    host.SyncBinding("tools.radial", m_tools.radial);
    flag("tools.controls", page == Tools::Page::Controls);
    flag("tools.guide", page == Tools::Page::Guide);
    flag("tools.workbench", page == Tools::Page::Workbench);
    flag("tools.console", page == Tools::Page::Console);
    flag("tools.classic", m_present.settings.gameplay.classic_controls);
    host.SyncBinding("tools.toast", m_tools.toast);
    host.SyncBinding("tools.line", m_tools.line);
    host.SyncBinding("tools.result", m_tools.result);
    Str info;
    if (m_tools.metrics || m_tools.profile) info = MetricsText(m_tools.profile);
    if (page == Tools::Page::Workbench && !m_tools.station.empty()) {
        info = m_tools.station;
    } else if (m_tools.inspector || page == Tools::Page::Workbench || page == Tools::Page::Guide) {
        info += std::format("\n{}  {}   ({:.2f}, {:.2f}, {:.2f})", frame.active_mode, frame.location, frame.position.x,
                            frame.position.y, frame.position.z);
        for (const auto& [name, value] : frame.counters) info += std::format("\n{}   {}", name, value);
    }
    host.SyncBinding("tools.info", info);
}

Str Client::MetricsText(bool detailed) const {
    const auto& frame = m_sim.bridge.frame;
    auto info = std::format("{}x{}   {:.2f} ms   {:.0f} Hz sim", m_session.window_size.x, m_session.window_size.y,
                            m_tools.frame_ms, 1.0 / m_session.tick_seconds);
    if (detailed) {
        info += std::format("\n{} meshes   {} sprites   {} lights   {} textures", frame.world_meshes.size(),
                            frame.world_sprites.size(), frame.local_lights.size(), frame.textures.size());
    }
    return info;
}

void Client::SyncControlHints() const {
    auto& host = *m_present.overlay_host;
    const auto& map = m_present.window.ActionMap();
    const auto family = m_present.window.ActiveInputGlyphFamily();
    using enum sim::InputActionGlyph;
    const auto label = [&](StrView key, u32 bit, sim::InputActionGlyph action) {
        const auto text = family == sim::InputGlyphFamily::Keyboard || family == sim::InputGlyphFamily::ClassicKeyboard
                              ? map.FormatActionKeys(bit)
                              : Str{sim::ResolveButtonGlyph(family, action).text};
        host.SyncBinding(key, text);
    };
    label("tools.confirm", InputKeyConfirm, Confirm);
    label("tools.cancel", InputKeyCancel, Cancel);
    label("tools.dash", InputKeyDash, Cancel);
    const auto* module = m_sim.host.ModuleApi();
    const bool west_menu = module && (module->flags & contract::kModuleFlagWestMenu);
    label("tools.camp", InputKeyPartyMenu, west_menu ? Auxiliary : Menu);
    label("tools.action", InputKeyAction, west_menu ? Menu : Auxiliary);
    label("tools.leader", InputKeyPrevious, ShoulderL);
    label("tools.view", InputKeyNext, ShoulderR);
    label("tools.start", InputKeyMenu, Start);
    label("tools.map", InputKeySelect, Select);
    host.SyncBinding("tools.pause", map.FormatActionKeys(InputKeyPause));
}

void Client::UpdateTools() {
    if (!m_tools.toast.empty() && Clock::now() >= m_tools.expires) m_tools.toast.clear();
    const bool show = !m_tools.toast.empty() || m_tools.metrics || m_tools.profile || m_tools.inspector ||
                      m_tools.page != Tools::Page::None;
    if (!show && !m_tools.visible) return;
    auto* host = m_present.overlay_host.get();
    if (!host || !host->HasDocumentLoaded(kToolScreen)) return;
    if (show) SyncTools();
    if (show == m_tools.visible) return;
    m_tools.visible = show;
    (void)m_present.ui_router.SetScreenActive(kToolScreen, show);
    m_present.ui_router.SyncToHost(*host);
}
} // namespace client
