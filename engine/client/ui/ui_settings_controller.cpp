#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/client/ui/ui_viewmodel.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace client::ui {
namespace {

constexpr core::i32 kVolumeStepPercent = 10;
constexpr core::i32 kHapticsStepPercent = 10;

[[nodiscard]] core::Str FormatRowValue(const MenuRow& row) {
    if (row.IsToggle() && row.get) {
        return row.get() != 0 ? core::Str{"On"} : core::Str{"Off"};
    }
    if (row.get) {
        const core::i32 val = row.get();
        if (row.format_value) return row.format_value(val);
        if (!row.options.empty() && val >= 0 && static_cast<core::usize>(val) < row.options.size()) {
            return row.options[static_cast<core::usize>(val)];
        }
        return core::IntToStr(val);
    }
    if (row.detail) return row.detail();
    return {};
}

[[nodiscard]] core::StrView RowKindName(const MenuRow& row) noexcept {
    if (row.kind == MenuRowKind::Header) return "header";
    if (row.IsToggle()) return "toggle";
    if (row.IsEditableValue()) return "value";
    if (row.IsLink()) return "link";
    return "action";
}

} // namespace

void UiSettingsController::Initialize(settings::ClientSettings* settings, core::UVec2 viewport,
                                      bool document_ui_enabled, bool vanilla_locked) {
    m_settings = settings;
    m_viewport = viewport;
    m_document_ui_enabled = !vanilla_locked && document_ui_enabled;
    m_vanilla_locked = vanilla_locked;
    m_registry.Clear();
    m_nav.Clear();
    RegisterBuiltinPages();
    m_nav.Push("display", "row_ui_backend", 0.0f);
    m_initialized = true;
}

void UiSettingsController::RegisterBuiltinPages() {
    RegisterEnhancedRootTabs(m_registry);

    m_registry.AddPage(PageSpec{
        .id = "play",
        .tab_id = "play",
        .title = "Play",
        .help = "Resume gameplay or manage save slots.",
        .order = 0,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Action("Resume Game", {}, {}, {}, "Return to gameplay.");
                b.Action(
                    "UI Mode", {},
                    [this]() { return m_document_ui_enabled ? core::Str{"Modern"} : core::Str{"Classic"}; }, {},
                    "Switch between Classic Native and Modern Document UI.");
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "gameplay",
        .tab_id = "gameplay",
        .title = "Gameplay",
        .help = "Pacing, fast-forward, and assist options.",
        .order = 10,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_fast_forward",
                    .label = "Fast-Forward Speed",
                    .help = "Simulation speed multiplier while holding fast-forward.",
                    .min_value = 1,
                    .max_value = 4,
                    .step = 1,
                    .get =
                        [this]() {
                            return m_settings ? static_cast<core::i32>(m_settings->gameplay.fast_forward_speed) : 4;
                        },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings)
                                m_settings->gameplay.fast_forward_speed = static_cast<core::u32>(std::clamp(v, 1, 4));
                        },
                    .format_value = [](core::i32 v) { return std::format("{}x", v); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_screen_shake",
                    .label = "Screen Shake",
                    .help = "Camera impact trauma intensity.",
                    .min_value = 0,
                    .max_value = settings::kMaxScreenShake,
                    .step = 10,
                    .get = [this]() { return m_settings ? m_settings->gameplay.screen_shake : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings)
                                m_settings->gameplay.screen_shake = std::clamp(v, 0, settings::kMaxScreenShake);
                        },
                    .format_value = [](core::i32 v) { return std::format("{}%", v); },
                });
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "display",
        .tab_id = "display",
        .title = "Display",
        .help = "UI presentation mode, scaling, safe zones, and live preview.",
        .order = 20,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_ui_backend",
                    .label = "UI Presentation Mode",
                    .help = "Toggle between Classic Native UI and Modern Document UI.",
                    .toggle = true,
                    .enabled = !m_vanilla_locked,
                    .get = [this]() { return m_document_ui_enabled ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (!m_vanilla_locked) m_document_ui_enabled = (v != 0);
                        },
                    .format_value = [](core::i32 v) { return v != 0 ? core::Str{"Modern"} : core::Str{"Classic"}; },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_ui_scale",
                    .label = "UI Scale",
                    .help = "Density-independent UI scale (75% to 200%).",
                    .min_value = settings::kMinUiScalePercent,
                    .max_value = settings::kMaxUiScalePercent,
                    .step = settings::kUiScaleStepPercent,
                    .slider = true,
                    .get = [this]() { return UiScalePercent(); },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) {
                                m_settings->ui.ui_scale_percent =
                                    std::clamp(v, settings::kMinUiScalePercent, settings::kMaxUiScalePercent);
                            }
                        },
                    .format_value = [](core::i32 v) { return std::format("{}%", v); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_safe_clamp_16x9",
                    .label = "Ultrawide 16:9 HUD Clamp",
                    .help = "Keep HUD elements within centered 16:9 safe bounds on 21:9/32:9 monitors.",
                    .toggle = true,
                    .get = [this]() { return m_safe_clamp_16x9 ? 1 : 0; },
                    .set = [this](core::i32 v) { m_safe_clamp_16x9 = (v != 0); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Action,
                    .id = "preview-compare",
                    .label = "Blink Compare Preview",
                    .help = "Toggle before/after preview comparison in the live viewport.",
                });
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "audio",
        .tab_id = "audio",
        .title = "Audio",
        .help = "Master volume and mute controls.",
        .order = 30,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_master_volume",
                    .label = "Master Volume",
                    .help = "Overall output gain.",
                    .min_value = 0,
                    .max_value = 100,
                    .step = kVolumeStepPercent,
                    .slider = true,
                    .get =
                        [this]() {
                            if (!m_settings) return 100;
                            return static_cast<core::i32>(std::lround(m_settings->audio.volume * 100.0f));
                        },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) {
                                m_settings->audio.volume = static_cast<core::f32>(std::clamp(v, 0, 100)) / 100.0f;
                            }
                        },
                    .format_value = [](core::i32 v) { return std::format("{}%", v); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_audio_muted",
                    .label = "Mute Audio",
                    .help = "Silence all audio buses.",
                    .toggle = true,
                    .get = [this]() { return (m_settings && m_settings->audio.muted) ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) m_settings->audio.muted = (v != 0);
                        },
                });
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "controls",
        .tab_id = "controls",
        .title = "Controls",
        .help = "Controller haptics and prompt glyphs.",
        .order = 40,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_haptics_ui",
                    .label = "UI Haptics",
                    .help = "Subtle tactile click on menu actions.",
                    .toggle = true,
                    .get = [this]() { return (m_settings && m_settings->gameplay.vibration_ui) ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) m_settings->gameplay.vibration_ui = (v != 0);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_haptics_strength",
                    .label = "Vibration Strength",
                    .help = "Master controller rumble strength.",
                    .min_value = 0,
                    .max_value = settings::kMaxVibrationStrength,
                    .step = kHapticsStepPercent,
                    .slider = true,
                    .get = [this]() { return m_settings ? m_settings->gameplay.vibration_strength : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) {
                                m_settings->gameplay.vibration_strength =
                                    std::clamp(v, 0, settings::kMaxVibrationStrength);
                            }
                        },
                    .format_value = [](core::i32 v) { return std::format("{}%", v); },
                });
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "system",
        .tab_id = "system",
        .title = "System",
        .help = "Accessibility, contrast, reduced motion, and mods.",
        .order = 50,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.LinkPage("system.accessibility", "Accessibility", {}, "WCAG AAA");
                b.LinkPage("system.mods", "Mods");
                b.LinkPage("system.mod_store", "Mod Store");
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "system.accessibility",
        .tab_id = "system",
        .parent_id = "system",
        .title = "Accessibility",
        .help = "High-contrast AAA palette, reduced motion, and text legibility.",
        .order = 0,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_high_contrast",
                    .label = "High Contrast Mode (AAA)",
                    .help = "Raises text and border contrast to >= 7:1.",
                    .toggle = true,
                    .get = [this]() { return m_high_contrast ? 1 : 0; },
                    .set = [this](core::i32 v) { m_high_contrast = (v != 0); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_reduced_motion",
                    .label = "Reduced Motion",
                    .help = "Disables animated UI transitions and damage bar trailing.",
                    .toggle = true,
                    .get = [this]() { return ReducedMotionEnabled() ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) m_settings->video.reduced_motion = (v != 0);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_flash_reduction",
                    .label = "Flash Reduction",
                    .help = "Limits screen flashes per XAG 118 safety floors.",
                    .toggle = true,
                    .get = [this]() { return (m_settings && m_settings->ui.flash_reduction) ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) m_settings->ui.flash_reduction = (v != 0);
                        },
                });
            },
    });
}

MenuContext UiSettingsController::MakeContext() const {
    MenuContext ctx{};
    if (const TabNavEntry* cur = m_nav.Current()) ctx.page_id = cur->page_id;
    return ctx;
}

void UiSettingsController::SelectTab(core::StrView tab_id) {
    const TabSpec* tab = m_registry.FindTab(tab_id);
    const core::Str target = (tab != nullptr && !tab->root_page.empty()) ? tab->root_page : core::Str{tab_id};
    if (m_registry.FindPage(target) == nullptr) return;
    m_nav.Clear();
    m_nav.Push(target);
}

void UiSettingsController::SyncViewModel(IOverlayHost& host, core::Span<const SettingsModEntry> mods) {
    if (!m_initialized || !host.IsInitialized()) return;

    MenuContext ctx = MakeContext();
    const core::StrView active_page = ctx.page_id.empty() ? core::StrView{"display"} : core::StrView{ctx.page_id};
    const PageSpec* spec = m_registry.FindPage(active_page);
    const core::StrView active_tab = spec != nullptr ? core::StrView{spec->tab_id} : core::StrView{"display"};

    host.SyncTypedBinding("settings.active_tab", ViewModelValue::Text(active_tab));
    host.SyncTypedBinding("settings.active_page", ViewModelValue::Text(active_page));
    host.SyncTypedBinding("settings.breadcrumb", ViewModelValue::Text(m_registry.Breadcrumb(active_page, ctx, true)));
    host.SyncTypedBinding("settings.can_go_back", ViewModelValue::Bool(m_nav.Depth() > 1u));
    host.SyncTypedBinding("settings.resolution",
                          ViewModelValue::Text(std::format("{}x{}", m_viewport.x, m_viewport.y)));
    host.SyncTypedBinding("settings.backend_name", ViewModelValue::Text(m_document_ui_enabled ? "Modern" : "Classic"));
    const core::i32 vol_pct =
        m_settings != nullptr ? static_cast<core::i32>(std::lround(m_settings->audio.volume * 100.0f)) : 100;
    host.SyncTypedBinding("settings.master_volume",
                          ViewModelValue::Text((m_settings != nullptr && m_settings->audio.muted)
                                                   ? core::Str{"Muted"}
                                                   : std::format("{}%", vol_pct)));
    host.SyncTypedBinding(
        "settings.haptics_enabled",
        ViewModelValue::Text((m_settings != nullptr && m_settings->gameplay.vibration_ui) ? "On" : "Off"));
    host.SyncTypedBinding("settings.ui_scale", ViewModelValue::Text(std::format("{}%", UiScalePercent())));
    host.SyncTypedBinding("settings.high_contrast", ViewModelValue::Bool(m_high_contrast));
    host.SyncTypedBinding("settings.reduced_motion", ViewModelValue::Bool(ReducedMotionEnabled()));
    host.SyncTypedBinding("settings.safe_clamp_16x9", ViewModelValue::Bool(m_safe_clamp_16x9));

    const auto tabs = m_registry.Tabs(ctx);
    for (core::usize i = 0u; i < tabs.size(); ++i) {
        const core::Str prefix = std::format("settings.tabs[{}].", i);
        host.SyncTypedBinding(prefix + "id", ViewModelValue::Text(tabs[i]->id));
        host.SyncTypedBinding(prefix + "action", ViewModelValue::Text("tab-" + tabs[i]->id));
        host.SyncTypedBinding(prefix + "title", ViewModelValue::Text(PageRegistry::LocalizedTabTitle(*tabs[i], ctx)));
        host.SyncTypedBinding(prefix + "active", ViewModelValue::Bool(tabs[i]->id == active_tab));
    }
    host.SyncTypedBinding("settings.tabs.size", ViewModelValue::Int(static_cast<core::i64>(tabs.size())));

    const BuiltPage built = m_registry.BuildPage(active_page, ctx);
    for (core::usize i = 0u; i < built.rows.size(); ++i) {
        const MenuRow& row = built.rows[i];
        const core::Str prefix = std::format("settings.rows[{}].", i);
        host.SyncTypedBinding(prefix + "index", ViewModelValue::Int(static_cast<core::i64>(i)));
        host.SyncTypedBinding(prefix + "id", ViewModelValue::Text(row.StableId()));
        host.SyncTypedBinding(prefix + "label", ViewModelValue::Text(row.label));
        host.SyncTypedBinding(prefix + "help", ViewModelValue::Text(row.help));
        host.SyncTypedBinding(prefix + "value", ViewModelValue::Text(FormatRowValue(row)));
        host.SyncTypedBinding(prefix + "kind", ViewModelValue::Text(RowKindName(row)));
        host.SyncTypedBinding(prefix + "enabled", ViewModelValue::Bool(row.enabled));
        host.SyncTypedBinding(prefix + "is_toggle", ViewModelValue::Bool(row.IsToggle()));
        host.SyncTypedBinding(prefix + "is_value", ViewModelValue::Bool(row.IsEditableValue()));
        host.SyncTypedBinding(prefix + "is_link", ViewModelValue::Bool(row.IsLink()));
        host.SyncTypedBinding(prefix + "is_header", ViewModelValue::Bool(row.kind == MenuRowKind::Header));
    }
    host.SyncTypedBinding("settings.rows.size", ViewModelValue::Int(static_cast<core::i64>(built.rows.size())));

    for (core::usize i = 0u; i < mods.size(); ++i) {
        const core::Str prefix = std::format("mods[{}].", i);
        host.SyncTypedBinding(prefix + "name", ViewModelValue::Text(mods[i].name));
        host.SyncTypedBinding(prefix + "version", ViewModelValue::Text(mods[i].version));
        host.SyncTypedBinding(prefix + "enabled", ViewModelValue::Text(mods[i].enabled ? "Enabled" : "Disabled"));
    }
    host.SyncTypedBinding("mods.size", ViewModelValue::Int(static_cast<core::i64>(mods.size())));
}

SettingsActionResult UiSettingsController::HandleAction(const OverlayAction& action,
                                                        settings::DisplayPreviewSession& preview,
                                                        StudioPreviewCompare& compare, core::UVec2 viewport) {
    SettingsActionResult res{.document_ui_enabled = m_document_ui_enabled};
    if (!m_initialized) return res;
    m_viewport = viewport;

    const core::StrView id = action.action_id;
    if (id.starts_with("tab-")) {
        const core::StrView tab_id = id.substr(4u);
        SelectTab(tab_id);
        if (tab_id == "display" && m_settings != nullptr && !preview.Active()) {
            preview.Begin(*m_settings, viewport);
            compare = {};
        }
        res.handled = true;
        return res;
    }

    if (id == "system-accessibility") {
        m_nav.Push("system.accessibility");
        res.handled = true;
        return res;
    }

    if (id == "settings-back") {
        if (!m_nav.Back()) res.close_requested = true;
        res.handled = true;
        return res;
    }

    if (id == "settings-close") {
        res.handled = true;
        res.close_requested = true;
        return res;
    }

    if (id == "settings-backend-switch") {
        if (!m_vanilla_locked) {
            m_document_ui_enabled = !m_document_ui_enabled;
            res.backend_toggled = true;
            res.document_ui_enabled = m_document_ui_enabled;
            res.settings_changed = true;
        }
        res.handled = true;
        return res;
    }

    if (id == "settings-safe-clamp") {
        m_safe_clamp_16x9 = !m_safe_clamp_16x9;
        res.settings_changed = true;
        res.handled = true;
        return res;
    }

    if (id == "settings-scale-down" || id == "settings-scale-up") {
        if (m_settings != nullptr) {
            const core::i32 delta =
                (id == "settings-scale-up") ? settings::kUiScaleStepPercent : -settings::kUiScaleStepPercent;
            m_settings->ui.ui_scale_percent = std::clamp(m_settings->ui.ui_scale_percent + delta,
                                                         settings::kMinUiScalePercent, settings::kMaxUiScalePercent);
            res.settings_changed = true;
        }
        res.handled = true;
        return res;
    }

    if (id == "settings-volume-down" || id == "settings-volume-up") {
        if (m_settings != nullptr) {
            const core::f32 delta = (id == "settings-volume-up") ? 0.1f : -0.1f;
            m_settings->audio.volume = std::clamp(m_settings->audio.volume + delta, 0.0f, 1.0f);
            if (id == "settings-volume-up" && m_settings->audio.volume > 0.0f) m_settings->audio.muted = false;
            res.settings_changed = true;
        }
        res.handled = true;
        return res;
    }

    if (id == "settings-haptics") {
        if (m_settings != nullptr) {
            m_settings->gameplay.vibration_ui = !m_settings->gameplay.vibration_ui;
            res.settings_changed = true;
        }
        res.handled = true;
        return res;
    }

    if (id == "settings-high-contrast") {
        m_high_contrast = !m_high_contrast;
        res.settings_changed = true;
        res.handled = true;
        return res;
    }

    if (id == "settings-reduced-motion") {
        if (m_settings != nullptr) {
            m_settings->video.reduced_motion = !m_settings->video.reduced_motion;
            res.settings_changed = true;
        }
        res.handled = true;
        return res;
    }

    if (id == "settings-row-activate" || id == "settings-row-inc" || id == "settings-row-dec") {
        core::usize row_idx = 0u;
        const char* end = action.value.data() + action.value.size();
        const auto parsed = std::from_chars(action.value.data(), end, row_idx);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return res;
        MenuContext ctx = MakeContext();
        const BuiltPage built = m_registry.BuildPage(ctx.page_id, ctx);
        if (row_idx >= built.rows.size()) return res;
        const MenuRow& row = built.rows[row_idx];
        if (!row.enabled) {
            res.handled = true;
            return res;
        }
        const bool was_doc = m_document_ui_enabled;
        if (row.IsLink() && !row.link_page.empty()) {
            m_nav.Push(row.link_page);
        } else if (row.IsToggle() && row.get && row.set) {
            row.set(row.get() == 0 ? 1 : 0);
            res.settings_changed = true;
        } else if (row.IsEditableValue() && row.get && row.set) {
            const core::i32 step = std::max(1, row.step);
            const core::i32 cur = row.get();
            core::i32 next = cur;
            if (id == "settings-row-dec") {
                next = std::max(row.min_value, cur - step);
            } else {
                next = cur + step;
                if (next > row.max_value) next = (id == "settings-row-activate") ? row.min_value : row.max_value;
            }
            row.set(next);
            res.settings_changed = true;
        } else if (row.id == "preview-compare") {
            if (m_settings != nullptr && !preview.Active()) preview.Begin(*m_settings, viewport);
            compare.SetMode(StudioCompareMode::Blink);
            compare.ToggleBlink();
            preview.SetCompareHeld(compare.BlinkShowingB());
            res.settings_changed = true;
        } else if (row.run) {
            row.run();
            res.settings_changed = true;
        }
        if (was_doc != m_document_ui_enabled) {
            res.backend_toggled = true;
            res.document_ui_enabled = m_document_ui_enabled;
        }
        res.handled = true;
        return res;
    }

    return res;
}

} // namespace client::ui
