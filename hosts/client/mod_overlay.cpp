#include "mod_overlay.hpp"

#include <engine/client/mod_storage.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/log/log.hpp>

#include <utility>
#include <vector>

namespace client {

using namespace core;
using sim::ModOptions;
using sim::ModSetting;
using sim::ModStateSnapshot;

void ModOverlay::LoadProfile(StrView profile_dir) {
    m_preferences.reset();
    m_bound_options = nullptr;
    if (profile_dir.empty()) return;
    auto preferences = ModPreferences::Open(profile_dir);
    if (!preferences) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Mods, "Unreadable mod profile. Saving disabled.");
        return;
    }
    m_preferences.emplace(std::move(*preferences));
}

ModStateSnapshot ModOverlay::InitialState() const {
    return m_preferences ? m_preferences->State() : ModStateSnapshot{};
}

bool ModOverlay::SaveBlobs(const sim::ModSaveStore& saves) {
    return !m_preferences || m_preferences->SaveBlobs(saves).has_value();
}

bool ModOverlay::Consume(sim::InputSnapshot& input, ModOptions* options) {
    const bool toggle = (input.pressed_mask & InputKeyMods) != 0;
    input.held_mask &= ~InputKeyMods;
    input.pressed_mask &= ~InputKeyMods;
    if (options && options->Rows().empty()) options = nullptr;
    Sync(options);
    if (!options) return false;
    if ((input.pressed_mask & InputKeyReload) != 0) {
        if (IsOpen()) {
            Close();
            input = {};
            input.pressed_mask = InputKeyReload;
        }
        return false;
    }
    if (toggle) {
        if (IsOpen())
            Close();
        else
            Open();
        input = {};
        return true;
    }
    if (!IsOpen()) return false;
    HandleInput(input, *options);
    return true;
}

void ModOverlay::Open() noexcept {
    m_input.Reset();
    m_input.Open();
    m_view.Invalidate();
    m_status.clear();
}

void ModOverlay::Close() noexcept {
    m_input.Close();
    m_view.Invalidate();
    m_status.clear();
}

void ModOverlay::InvalidateViews() noexcept {
    m_input.Invalidate();
    m_view.Invalidate();
}

bool ModOverlay::HandleInput(sim::InputSnapshot& input, ModOptions& options) {
    if (!m_input.IsOpen()) return false;
    ModMenuInputResult result = m_input.Handle(input, options);
    input = {};

    if (result.error) {
        m_status = result.error->message;
    } else if (!result.message.empty()) {
        m_status = std::move(result.message);
    }
    if (result.action == ModMenuInputAction::CommitEdit && result.value_changed) SaveSettings(options);
    if (result.action == ModMenuInputAction::OpenPage || result.action == ModMenuInputAction::BackPage) {
        InvalidateViews();
    }
    if (!m_input.IsOpen()) {
        m_view.Invalidate();
        m_status.clear();
    }
    return m_input.IsOpen();
}

void ModOverlay::SaveSettings(const ModOptions& options) {
    if (!m_preferences) {
        if (m_status.empty()) m_status = "Profile unavailable";
        return;
    }

    const auto current = m_preferences->Settings();
    std::vector<ModSetting> settings(current.begin(), current.end());
    options.MergeSettings(settings);
    auto saved = m_preferences->Save(settings);
    if (!saved) {
        ENGINE_LOG_CH_WARN(core::LogChannel::Mods, "failed to save mod settings");
        m_status = "Mod settings save failed";
        return;
    }
    if (m_status.empty()) m_status = "Settings saved";
}

void ModOverlay::Draw(sim::RenderFrameOutput& frame, const ModOptions& options, u32 physical_width,
                      u32 physical_height) {
    if (!m_input.IsOpen()) return;
    m_view.Draw(frame, m_input.CachedPage(options), m_status, physical_width, physical_height);
}

void ModOverlay::Reclaim(sim::RenderFrameOutput& frame) noexcept {
    m_view.Reclaim(frame);
}

void ModOverlay::Invalidate() noexcept {
    m_input.Reset();
    m_view.Invalidate();
    m_status.clear();
}

void ModOverlay::Sync(const ModOptions* options) noexcept {
    if (options == nullptr) {
        m_bound_options = nullptr;
        if (IsOpen()) Close();
        return;
    }
    if (options == m_bound_options) return;
    m_bound_options = options;
    Invalidate();
}

} // namespace client
