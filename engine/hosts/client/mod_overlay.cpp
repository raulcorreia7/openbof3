#include "mod_overlay.hpp"

#include <engine/client/mod_storage.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/log.hpp>

#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::sim::ModOptions;
using engine::sim::ModSetting;
using engine::sim::ModStateSnapshot;

void ModOverlay::load_profile(StrView profile_dir) {
    preferences_.reset();
    bound_options_ = nullptr;
    if (profile_dir.empty()) return;
    auto preferences = ModPreferences::open(profile_dir);
    if (!preferences) {
        ENGINE_LOG_CH_WARN(engine::core::LogChannel::Mods, "Unreadable mod profile. Saving disabled.");
        return;
    }
    preferences_.emplace(std::move(*preferences));
}

ModStateSnapshot ModOverlay::initial_state() const {
    return preferences_ ? preferences_->state() : ModStateSnapshot{};
}

bool ModOverlay::save_blobs(const sim::ModSaveStore& saves) {
    return !preferences_ || preferences_->save_blobs(saves).has_value();
}

bool ModOverlay::consume(sim::InputSnapshot& input, ModOptions* options) {
    const bool toggle = (input.pressed_mask & InputKeyMods) != 0;
    input.held_mask &= ~InputKeyMods;
    input.pressed_mask &= ~InputKeyMods;
    if (options && options->rows().empty()) options = nullptr;
    sync(options);
    if (!options) return false;
    if ((input.pressed_mask & InputKeyReload) != 0) {
        if (is_open()) {
            close();
            input = {};
            input.pressed_mask = InputKeyReload;
        }
        return false;
    }
    if (toggle) {
        if (is_open())
            close();
        else
            open();
        input = {};
        return true;
    }
    if (!is_open()) return false;
    handle_input(input, *options);
    return true;
}

void ModOverlay::open() noexcept {
    input_.reset();
    input_.open();
    view_.invalidate();
    status_.clear();
}

void ModOverlay::close() noexcept {
    input_.close();
    view_.invalidate();
    status_.clear();
}

void ModOverlay::invalidate_views() noexcept {
    input_.invalidate();
    view_.invalidate();
}

bool ModOverlay::handle_input(sim::InputSnapshot& input, ModOptions& options) {
    if (!input_.is_open()) return false;
    ModMenuInputResult result = input_.handle(input, options);
    input = {};

    if (result.error) {
        status_ = result.error->message;
    } else if (!result.message.empty()) {
        status_ = std::move(result.message);
    }
    if (result.action == ModMenuInputAction::CommitEdit && result.value_changed) save_settings(options);
    if (result.action == ModMenuInputAction::OpenPage || result.action == ModMenuInputAction::BackPage) {
        invalidate_views();
    }
    if (!input_.is_open()) {
        view_.invalidate();
        status_.clear();
    }
    return input_.is_open();
}

void ModOverlay::save_settings(const ModOptions& options) {
    if (!preferences_) {
        if (status_.empty()) status_ = "Profile unavailable";
        return;
    }

    const auto current = preferences_->settings();
    std::vector<ModSetting> settings(current.begin(), current.end());
    options.merge_settings(settings);
    auto saved = preferences_->save(settings);
    if (!saved) {
        ENGINE_LOG_CH_WARN(engine::core::LogChannel::Mods, "failed to save mod settings");
        status_ = "Mod settings save failed";
        return;
    }
    if (status_.empty()) status_ = "Settings saved";
}

void ModOverlay::draw(sim::RenderFrameOutput& frame, const ModOptions& options, u32 physical_width,
                      u32 physical_height) {
    if (!input_.is_open()) return;
    view_.draw(frame, input_.cached_page(options), status_, physical_width, physical_height);
}

void ModOverlay::reclaim(sim::RenderFrameOutput& frame) noexcept {
    view_.reclaim(frame);
}

void ModOverlay::invalidate() noexcept {
    input_.reset();
    view_.invalidate();
    status_.clear();
}

void ModOverlay::sync(const ModOptions* options) noexcept {
    if (options == nullptr) {
        bound_options_ = nullptr;
        if (is_open()) close();
        return;
    }
    if (options == bound_options_) return;
    bound_options_ = options;
    invalidate();
}

} // namespace engine::client
