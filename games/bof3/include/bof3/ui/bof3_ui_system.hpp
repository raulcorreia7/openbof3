#pragma once

// Runtime coordinator for BoF3 RmlUi screens and NativeOverlayBackend fallback.
// Supports live bof3.classic <-> bof3.modern theme swaps and live backend hot-swapping.

#include <bof3/ui/bof3_ui_viewmodel.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>

#include <vector>

namespace bof3::ui {

struct UIScreenSource {
    Bof3UIScreen screen = Bof3UIScreen::Title;
    Str rml_markup{};
    Str overlay_toml{};
};

class Bof3UISystem {
public:
    Bof3UISystem() = default;

    void register_screen(UIScreenSource source);
    void attach_backend(client::IUIBackend* backend);
    [[nodiscard]] client::IUIBackend* backend() const noexcept { return backend_; }

    void set_theme(Bof3UITheme theme);
    [[nodiscard]] Bof3UITheme theme() const noexcept { return view_model_.theme(); }

    bool set_active_screen(Bof3UIScreen screen);
    [[nodiscard]] Bof3UIScreen active_screen() const noexcept { return active_screen_; }

    [[nodiscard]] u64 push_notification(const client::NotificationRequest& request);
    bool handle_input(const client::UIInputEvent& event);
    usize sync_and_update(f32 dt_seconds);
    usize render(const client::UIRenderTarget& target);

    [[nodiscard]] Bof3UIViewModel& view_model() noexcept { return view_model_; }
    [[nodiscard]] const Bof3UIViewModel& view_model() const noexcept { return view_model_; }
    [[nodiscard]] const client::NotificationCenter& notifications() const noexcept { return notifications_; }
    [[nodiscard]] usize registered_screen_count() const noexcept { return screens_.size(); }

private:
    const UIScreenSource* find_screen(Bof3UIScreen screen) const noexcept;
    bool mount_active_on_backend();
    [[nodiscard]] static StrView markup_for_backend(const UIScreenSource& source, const client::IUIBackend& backend);

    Bof3UIViewModel view_model_;
    client::NotificationCenter notifications_;
    std::vector<UIScreenSource> screens_;
    client::IUIBackend* backend_ = nullptr;
    Bof3UIScreen active_screen_ = Bof3UIScreen::Title;
};

} // namespace bof3::ui
