#include <engine/core/utf8.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/process.hpp>

#include "client.hpp"

#include <filesystem>
#include <format>
#include <limits>
#include <stdexcept>
#include <utility>

namespace client {
using namespace core;

namespace {
using Clock = std::chrono::steady_clock;

[[nodiscard]] f64 ElapsedMs(Clock::time_point start) noexcept {
    return std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
}

[[nodiscard]] Expected<void, Str> BuildModule(const Str& path) {
    const auto module = PathFromUtf8(path);
    const auto output = module.parent_path();
    const auto build = output.parent_path();
    if (output.empty() || !std::filesystem::is_regular_file(build / "build.ninja")) {
        return std::unexpected(Str{"Expected a module in the Ninja build output"});
    }
    return platform::RunTool(
        {"ninja", "-C", PathToUtf8(build), "-j4", PathToUtf8(output.filename() / module.filename())});
}
} // namespace

void Client::CheckGameBuild(HotReloadDispatch& changes) {
    auto& session = m_session;
    session.rebuild_pending |= std::exchange(changes.build, false);
    if (session.build.valid()) {
        // A linker may create or truncate its output before the link is complete.
        changes.game = false;
        if (session.build.wait_for(std::chrono::seconds{0}) != std::future_status::ready) return;
        const auto result = session.build.get();
        if (!result) {
            Notify(std::format("Build failed in {:.1f} ms: {}", ElapsedMs(session.build_start), result.error()), true);
            session.build_start = {};
        } else {
            changes.game = true;
        }
    }
    if (!std::exchange(session.rebuild_pending, false)) return;
    changes.game = false;
    session.build_start = Clock::now();
    session.build = std::async(std::launch::async, &BuildModule, m_sim.host.SourcePath());
}

void Client::PollLiveHotReload() {
    auto& watcher = m_session.hot_reload_watcher;
    if (!watcher.Active()) return;
    auto changes = watcher.PollEvents();
    CheckGameBuild(changes);
    if (changes.game && !m_sim.host.SourceChanged()) {
        changes.game = false;
        m_session.build_start = {};
    }
    if (changes.Any()) Reload(changes);
}

void Client::ReloadDocuments() {
    auto* overlay = m_present.overlay_host.get();
    if (!overlay) return;
    const auto& path = m_sim.options.ui_document;
    if (!path.empty()) {
        const auto file = PathFromUtf8(path);
        const auto local = std::filesystem::is_regular_file(file);
        const auto markup = local ? platform::ReadFile(file, std::numeric_limits<usize>::max()) : Str{};
        overlay->UnloadAllDocuments();
        if (!(local ? overlay->LoadDocumentFromMemory(markup) : overlay->LoadDocument(path)))
            throw std::runtime_error("Cannot reload the preview document");
        return;
    }

    auto& router = m_present.ui_router;
    router.SyncToHost(*overlay);
    const auto previous = std::exchange(router, {});
    LoadSettingsTranslations();
    m_present.settings_ui.SyncViewModel(*overlay);
    LoadPackOverlayScreens();
    for (const auto& layer : previous.Stack().Entries()) {
        if (!layer.visible || !overlay->HasDocumentLoaded(layer.id)) continue;
        router.SetScreenActive(layer.id, true);
        router.RecordFocus(layer.id, previous.DesiredFocusElement(layer.id));
    }
    router.SyncToHost(*overlay);
    m_present.overlay_frame.InvalidateCache();
}

Expected<void, Str> Client::ReloadContent() {
    if (auto result = m_core.mounts.Reload(m_core.vfs, m_sim.host, m_sim.options); !result)
        return std::unexpected(std::move(result.error()));
    m_sim.rewind.InvalidateHistory();
    auto extensions = m_present.renderer.ReloadSpriteExtensions(m_core.vfs.Snapshot());
    if (!extensions) return std::unexpected(std::move(extensions.error()));
    return {};
}

void Client::Reload(HotReloadDispatch changes) {
    if (m_sim.options.vanilla) return;
    auto start = Clock::now();
    m_sim.late_input.clear();
    Str label;
    Str error;
    if (changes.game) {
        label = "game module";
        if (m_session.build.valid()) {
            Notify("Waiting for the game build");
            return;
        }
        if (m_session.build_start != Clock::time_point{}) start = std::exchange(m_session.build_start, {});
        auto& host = m_sim.host;
        const auto* api = host.ModuleApi();
        if (!api || (api->flags & contract::kModuleFlagHotReloadable) == 0u) {
            error = "Module does not support live reload";
        } else if (!host.ReloadDynamic(host.SourcePath())) {
            if (!host.IsLoaded()) throw std::runtime_error("game module rollback failed");
            error = "Game reload rejected. Previous module active";
        }
    }
    if (changes.content) {
        label = changes.shaders ? "mods, UI, assets and shaders" : "mods, UI and assets";
        if (auto result = ReloadContent(); !result) error = std::move(result.error());
    }
    if ((changes.content || changes.documents) && error.empty()) {
        if (!changes.content) label = "UI";
        try {
            ReloadDocuments();
        } catch (const std::exception& e) {
            error = e.what();
        }
    }
    if (changes.shaders) {
        if (!changes.content) label = "shaders";
        if (!m_present.renderer.ReloadShaders()) error = m_present.renderer.LastShaderError();
    }
    if (error.empty())
        Notify(std::format("Reloaded {} in {:.1f} ms", label, ElapsedMs(start)));
    else
        Notify(std::format("Reload failed in {:.1f} ms: {}", ElapsedMs(start), error), true);
}
} // namespace client
