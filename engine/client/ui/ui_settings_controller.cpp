#include <engine/client/ui/ui_settings_controller.hpp>
#include <engine/client/ui/ui_viewmodel.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace client::ui {
namespace {

void AddToggle(PageBuilder& page, core::Str id, core::Str label, core::Str help, bool* flag) {
    page.Add(MenuRow{
        .kind = MenuRowKind::Value,
        .id = std::move(id),
        .label = std::move(label),
        .help = std::move(help),
        .toggle = true,
        .get = [flag] { return flag && *flag ? 1 : 0; },
        .set =
            [flag](core::i32 v) {
                if (flag) *flag = v != 0;
            },
    });
}

constexpr core::i32 kFullVolumePercent = 100;
constexpr core::i32 kDisplayPageOrder = 20;
constexpr core::i32 kAudioPageOrder = 30;
constexpr core::i32 kControlsPageOrder = 40;
constexpr core::i32 kSystemPageOrder = 50;
constexpr core::i32 kVolumeStepPercent = 10;
constexpr core::i32 kHapticsStepPercent = 10;
constexpr core::i32 kMaxSaveShareScope = static_cast<core::i32>(SaveShareScope::SaveState);
constexpr core::i32 kMaxSaveShareCard = 1;
constexpr core::i32 kMaxSaveShareSlot = 15;

[[nodiscard]] core::StrView RowKindName(const MenuRow& row) noexcept {
    if (row.kind == MenuRowKind::Header) return "header";
    if (row.IsToggle()) return "toggle";
    if (row.IsEditableValue()) return "value";
    if (row.IsLink()) return "link";
    return "action";
}

} // namespace

void UiSettingsController::SetTranslations(core::i18n::StringTable translations) {
    if (!m_vanilla_locked) m_translations = std::move(translations);
}

void UiSettingsController::SetQrPreview(core::Str label, std::vector<core::Str> pages) {
    m_qr_preview.label = std::move(label);
    m_qr_preview.pages = std::move(pages);
    m_qr_preview.page_index = 0;
    ++m_qr_preview.generation;
}

SaveShareRequest UiSettingsController::CurrentSaveShareRequest() const noexcept {
    return SaveShareRequest{
        .scope = static_cast<SaveShareScope>(m_save_share_scope),
        .card_index = static_cast<core::u32>(m_save_share_card),
        .slot_1based =
            m_save_share_slot > 0 ? core::Opt<core::u32>{static_cast<core::u32>(m_save_share_slot)} : std::nullopt,
    };
}

core::StrView UiSettingsController::CurrentQrPayload() const noexcept {
    if (m_qr_preview.pages.empty()) return {};
    const auto idx = static_cast<core::usize>(
        std::clamp<core::i32>(m_qr_preview.page_index, 0, static_cast<core::i32>(m_qr_preview.pages.size()) - 1));
    return m_qr_preview.pages[idx];
}

void UiSettingsController::SyncQrViewModel(IOverlayHost& host, core::StrView active_page) const {
    const bool visible = active_page == "system.saves" && !m_qr_preview.pages.empty();
    host.SyncTypedBinding("settings.qr_visible", ViewModelValue::Bool(visible));
    if (!visible) {
        host.SyncTypedBinding("settings.qr_src", ViewModelValue::Text(""));
        host.SyncTypedBinding("settings.qr_caption", ViewModelValue::Text(""));
        return;
    }
    const core::i32 page_num = m_qr_preview.page_index + 1;
    const auto total = static_cast<core::i32>(m_qr_preview.pages.size());
    host.SyncTypedBinding("settings.qr_src", ViewModelValue::Text(std::format(
                                                 "qr://save/{}/{}", m_qr_preview.generation, m_qr_preview.page_index)));
    const core::Str caption = total <= 1
                                  ? std::format("{} ({} chars)", m_qr_preview.label, m_qr_preview.pages.front().size())
                                  : std::format("{} - QR Page {}/{}", m_qr_preview.label, page_num, total);
    host.SyncTypedBinding("settings.qr_caption", ViewModelValue::Text(caption));
}

core::Str UiSettingsController::Text(core::StrView key, core::StrView fallback) const {
    if (const auto hit = m_translations.TryFind(key)) return core::Str{*hit};
    if (key.starts_with("ui.tab.")) {
        const auto tab = key.substr(core::StrView{"ui.tab."}.size());
        const auto shared_key = std::format("tab.{}.label", tab == "gameplay" ? "game" : tab);
        if (const auto hit = m_translations.TryFind(shared_key)) return core::Str{*hit};
    }
    return core::Str{fallback};
}

core::Str UiSettingsController::BackendName(bool modern) const {
    return modern ? Text("ui.settings.modern", "Modern") : Text("ui.settings.classic", "Classic");
}

core::Str UiSettingsController::FormatRowValue(const MenuRow& row) const {
    if (row.IsToggle() && row.get && !row.format_value) {
        return row.get() != 0 ? Text("value.on", "On") : Text("value.off", "Off");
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

void UiSettingsController::Initialize(settings::ClientSettings* settings, core::UVec2 viewport,
                                      bool document_ui_enabled, bool vanilla_locked) {
    m_settings = settings;
    m_viewport = viewport;
    m_document_ui_enabled = !vanilla_locked && document_ui_enabled;
    m_vanilla_locked = vanilla_locked;
    m_translations.Clear();
    m_previewing_size = false;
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
        .label_key = "ui.tab.play",
        .title = "Play",
        .help = "Resume gameplay or manage save slots.",
        .order = 0,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Action(Text("action.resume.label", "Resume Game"), {}, {}, {},
                         Text("action.resume.help", "Return to gameplay."));
                b.Action(
                    Text("ui.settings.backend.label", "UI Mode"), {},
                    [this]() { return BackendName(m_document_ui_enabled); }, {},
                    Text("ui.settings.backend.help", "Switch between Classic Native and Modern Document UI."));
                b.LinkPage("system.saves", Text("submenu.saves.label", "Save Sharing"), {}, "Export / Import");
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "display",
        .tab_id = "display",
        .label_key = "ui.tab.display",
        .title = "Display",
        .help = "UI presentation mode, scaling, safe zones, and live preview.",
        .order = kDisplayPageOrder,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_ui_backend",
                    .label = Text("ui.settings.backend.label", "Menus"),
                    .help =
                        Text("ui.settings.backend.help", "Toggle between Classic Native UI and Modern Document UI."),
                    .toggle = true,
                    .enabled = !m_vanilla_locked,
                    .get = [this]() { return m_document_ui_enabled ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (!m_vanilla_locked) m_document_ui_enabled = (v != 0);
                        },
                    .format_value = [this](core::i32 v) { return BackendName(v != 0); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_ui_scale",
                    .label = Text("ui.settings.menu_size.label", "Menu Size"),
                    .help = Text("ui.settings.menu_size.help", "Density-independent UI scale (75% to 200%)."),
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
                    .label = Text("ui.settings.safe_hud.label", "Keep HUD in 16:9"),
                    .help = Text("ui.settings.safe_hud.help",
                                 "Keep HUD elements within centered 16:9 safe bounds on 21:9/32:9 monitors."),
                    .toggle = true,
                    .get = [this]() { return SafeClamp16x9Enabled() ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) m_settings->ui.safe_clamp_16x9 = (v != 0);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_precise_geometry",
                    .label = Text("setting.video.precise_geometry.label", "Precise Geometry"),
                    .help = Text("setting.video.precise_geometry.help", "Keep subpixel positions as the camera moves."),
                    .toggle = true,
                    .enabled = m_settings && !m_vanilla_locked,
                    .get = [this]() { return m_settings && m_settings->video.precise_geometry ? 1 : 0; },
                    .set = [this](core::i32 v) { m_settings->video.precise_geometry = v != 0; },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_fxaa",
                    .label = Text("ui.settings.smooth.label", "Smooth Edges"),
                    .help = Text("ui.settings.smooth.help",
                                 "Smooth scenery and sprite outlines while keeping details sharp."),
                    .toggle = true,
                    .enabled = m_settings && !m_vanilla_locked,
                    .get = [this]() { return m_settings && m_settings->video.FxaaEnabled() ? 1 : 0; },
                    .set =
                        [this](core::i32 v) {
                            m_settings->video.post_aa_mode =
                                static_cast<core::i32>(v ? settings::PostAaMode::Fxaa : settings::PostAaMode::None);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_camera_lock",
                    .label = Text("ui.settings.camera_lock.label", "Camera Lock"),
                    .help = Text("ui.settings.camera_lock.help",
                                 "Keep the original battle framing in previews. Scripted camera moves still play."),
                    .toggle = true,
                    .enabled = m_settings && !m_vanilla_locked,
                    .get =
                        [this]() { return m_vanilla_locked || (m_settings && m_settings->video.camera_lock) ? 1 : 0; },
                    .set = [this](core::i32 v) { m_settings->video.camera_lock = v != 0; },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Action,
                    .id = "preview-compare",
                    .label = Text("ui.settings.compare.label", "Compare menu size"),
                    .help = Text("ui.settings.compare.help", "Switch between the original and current menu sizes."),
                    .enabled = m_settings && !m_vanilla_locked,
                });
            },
    });

    m_registry.AddPage(PageSpec{
        .id = "audio",
        .tab_id = "audio",
        .label_key = "ui.tab.audio",
        .title = "Audio",
        .help = "Master volume and mute controls.",
        .order = kAudioPageOrder,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_master_volume",
                    .label = Text("setting.audio.volume.label", "Master Volume"),
                    .help = Text("setting.audio.volume.help", "Overall output gain."),
                    .min_value = 0,
                    .max_value = kFullVolumePercent,
                    .step = kVolumeStepPercent,
                    .slider = true,
                    .get =
                        [this]() {
                            if (!m_settings) return kFullVolumePercent;
                            return static_cast<core::i32>(std::lround(m_settings->audio.volume * kFullVolumePercent));
                        },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings) {
                                m_settings->audio.volume =
                                    static_cast<core::f32>(std::clamp(v, 0, kFullVolumePercent)) / kFullVolumePercent;
                            }
                        },
                    .format_value = [](core::i32 v) { return std::format("{}%", v); },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_audio_muted",
                    .label = Text("setting.audio.muted.label", "Mute Audio"),
                    .help = Text("setting.audio.muted.help", "Silence all audio buses."),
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
        .label_key = "ui.tab.controls",
        .title = "Controls",
        .help = "Controller haptics and prompt glyphs.",
        .order = kControlsPageOrder,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_fast_forward",
                    .label = Text("setting.qol.fast_forward_speed.label", "Fast-Forward Speed"),
                    .help = Text("ui.settings.fast_forward.help", "Speed while turbo is active. Tab toggles it."),
                    .min_value = 1,
                    .max_value = kMaxInteractiveSpeed,
                    .step = 1,
                    .get =
                        [this]() {
                            return m_settings ? static_cast<core::i32>(m_settings->gameplay.fast_forward_speed)
                                              : static_cast<core::i32>(kMaxInteractiveSpeed);
                        },
                    .set =
                        [this](core::i32 v) {
                            if (m_settings)
                                m_settings->gameplay.fast_forward_speed = static_cast<core::u32>(
                                    std::clamp(v, 1, static_cast<core::i32>(kMaxInteractiveSpeed)));
                        },
                    .format_value = [](core::i32 v) { return std::format("{}x", v); },
                });
                AddToggle(b, "row_classic_controls", Text("ui.settings.classic.label", "Classic emulator keys"),
                          Text("ui.settings.classic.help", "Use arrows, Z/X/A/S and Q/W. P becomes Start."),
                          m_settings ? &m_settings->gameplay.classic_controls : nullptr);
                AddToggle(b, "row_swap_buttons", Text("ui.settings.swap.label", "Swap Confirm and Cancel"),
                          Text("ui.settings.swap.help", "Swap the bottom and right gamepad buttons."),
                          m_settings ? &m_settings->gameplay.swap_confirm_cancel : nullptr);
                AddToggle(b, "row_haptics_ui", Text("setting.gameplay.vibration_ui.label", "Menu Vibration"),
                          Text("setting.gameplay.vibration_ui.help", "Subtle tactile click on menu actions."),
                          m_settings ? &m_settings->gameplay.vibration_ui : nullptr);
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_haptics_strength",
                    .label = Text("setting.gameplay.vibration_strength.label", "Vibration Strength"),
                    .help = Text("setting.gameplay.vibration_strength.help", "Master controller rumble strength."),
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
        .label_key = "ui.tab.system",
        .title = "System",
        .help = "Accessibility, contrast, reduced motion, and mods.",
        .order = kSystemPageOrder,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.LinkPage("system.accessibility", Text("submenu.accessibility.label", "Accessibility"), {},
                           "WCAG AAA");
                b.LinkPage("system.mods", Text("submenu.mods.label", "Mods"));
                b.LinkPage("system.mod_store", Text("submenu.mod_store.label", "Mod Store"));
                b.LinkPage("system.saves", Text("submenu.saves.label", "Save Sharing"), {}, "Export / Import");
            },
    });
    RegisterSaveSharePage();

    m_registry.AddPage(PageSpec{
        .id = "system.accessibility",
        .tab_id = "system",
        .parent_id = "system",
        .label_key = "submenu.accessibility.label",
        .title = "Accessibility",
        .help = "High-contrast AAA palette, reduced motion, and text legibility.",
        .order = 0,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                AddToggle(b, "row_high_contrast", Text("ui.settings.contrast.label", "High Contrast"),
                          Text("ui.settings.contrast.help", "Raises text and border contrast to >= 7:1."),
                          m_settings ? &m_settings->ui.high_contrast : nullptr);
                AddToggle(b, "row_reduced_motion", Text("setting.video.reduced_motion.label", "Reduced Motion"),
                          Text("ui.settings.reduced_motion.help",
                               "Disables animated UI transitions and damage bar trailing."),
                          m_settings ? &m_settings->video.reduced_motion : nullptr);
                AddToggle(
                    b, "row_flash_reduction", Text("setting.video.flash_reduction.label", "Flash Reduction"),
                    Text("setting.video.flash_reduction.help", "Limits screen flashes per XAG 118 safety floors."),
                    m_settings ? &m_settings->ui.flash_reduction : nullptr);
                AddToggle(b, "row_neutral_theme", Text("ui.settings.neutral.label", "Neutral theme"),
                          Text("ui.settings.neutral.help", "Use monochrome panels, frames and pointers."),
                          m_settings ? &m_settings->ui.neutral_theme : nullptr);
            },
    });
}

void UiSettingsController::RegisterSaveSharePage() {
    m_registry.AddPage(PageSpec{
        .id = "system.saves",
        .tab_id = "system",
        .parent_id = "system",
        .label_key = "submenu.saves.label",
        .title = "Save Sharing",
        .help = "Export or import individual saves, full memory cards, or multi-card bundles via clipboard.",
        .order = 0,
        .build =
            [this](PageBuilder& b, MenuContext&) {
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_save_share_scope",
                    .label = Text("ui.saves.scope.label", "Export Scope"),
                    .help = Text("ui.saves.scope.help",
                                 "Choose an individual save slot, full memory card, all cards, or save state."),
                    .min_value = 0,
                    .max_value = kMaxSaveShareScope,
                    .step = 1,
                    .get = [this]() { return m_save_share_scope; },
                    .set = [this](core::i32 v) { m_save_share_scope = std::clamp(v, 0, kMaxSaveShareScope); },
                    .options =
                        {
                            Text("ui.saves.scope.slot", "Individual Save"),
                            Text("ui.saves.scope.card", "Full Memory Card"),
                            Text("ui.saves.scope.cards", "All Memory Cards"),
                            Text("ui.saves.scope.state", "Save State"),
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_save_share_card",
                    .label = Text("ui.saves.card.label", "Memory Card"),
                    .help = Text("ui.saves.card.help", "Target card for single-card or slot export and import."),
                    .min_value = 0,
                    .max_value = kMaxSaveShareCard,
                    .step = 1,
                    .get = [this]() { return m_save_share_card; },
                    .set = [this](core::i32 v) { m_save_share_card = std::clamp(v, 0, kMaxSaveShareCard); },
                    .options =
                        {
                            Text("ui.saves.card.1", "Card 1"),
                            Text("ui.saves.card.2", "Card 2"),
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_save_share_slot",
                    .label = Text("ui.saves.slot.label", "Save Slot"),
                    .help = Text("ui.saves.slot.help",
                                 "Auto uses the first occupied slot on export and first free slot on import."),
                    .min_value = 0,
                    .max_value = kMaxSaveShareSlot,
                    .step = 1,
                    .get = [this]() { return m_save_share_slot; },
                    .set = [this](core::i32 v) { m_save_share_slot = std::clamp(v, 0, kMaxSaveShareSlot); },
                    .format_value =
                        [this](core::i32 v) {
                            return v <= 0 ? Text("ui.saves.slot.auto", "Auto") : std::format("Slot {}", v);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Action,
                    .id = "row_save_export_clipboard",
                    .label = Text("ui.saves.export_copy.label", "Copy Save String & QR"),
                    .help = Text("ui.saves.export_copy.help",
                                 "Encode the selected save scope to clipboard and render a scannable offline QR code."),
                    .enabled = static_cast<bool>(m_save_share_actions.export_clipboard),
                    .detail = [this]() { return Text("ui.saves.export_copy.btn", "Export"); },
                    .run =
                        [this]() {
                            if (m_save_share_actions.export_clipboard) {
                                m_save_share_actions.export_clipboard(CurrentSaveShareRequest());
                            }
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Value,
                    .id = "row_save_qr_page",
                    .label = Text("ui.saves.qr_page.label", "QR Page"),
                    .help = Text("ui.saves.qr_page.help", "Step through paged QR codes for multi-chunk saves."),
                    .min_value = 0,
                    .max_value = std::max<core::i32>(0, static_cast<core::i32>(m_qr_preview.pages.size()) - 1),
                    .step = 1,
                    .enabled = m_qr_preview.pages.size() > 1u,
                    .get = [this]() { return m_qr_preview.page_index; },
                    .set =
                        [this](core::i32 v) {
                            const auto hi =
                                std::max<core::i32>(0, static_cast<core::i32>(m_qr_preview.pages.size()) - 1);
                            m_qr_preview.page_index = std::clamp(v, 0, hi);
                        },
                    .format_value =
                        [this](core::i32 v) {
                            const auto total = static_cast<core::i32>(m_qr_preview.pages.size());
                            return total <= 0 ? core::Str{"-"} : std::format("{} / {}", v + 1, total);
                        },
                });
                b.Add(MenuRow{
                    .kind = MenuRowKind::Action,
                    .id = "row_save_import_clipboard",
                    .label = Text("ui.saves.import.label", "Import from Clipboard"),
                    .help = Text("ui.saves.import.help",
                                 "Import a compressed save string from clipboard (creates .bak backup)."),
                    .enabled = static_cast<bool>(m_save_share_actions.import_clipboard),
                    .detail = [this]() { return Text("ui.saves.import.btn", "Import"); },
                    .run =
                        [this]() {
                            if (m_save_share_actions.import_clipboard) {
                                m_save_share_actions.import_clipboard(CurrentSaveShareRequest());
                            }
                        },
                });
            },
    });
}

MenuContext UiSettingsController::MakeContext() const {
    MenuContext ctx{};
    ctx.localize = [this](core::StrView key, core::StrView fallback) { return Text(key, fallback); };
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

void UiSettingsController::SyncSettingsRows(IOverlayHost& host, const BuiltPage& built) const {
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
}

void UiSettingsController::SyncViewModel(IOverlayHost& host, core::Span<const SettingsModEntry> mods) {
    if (!m_initialized || !host.IsInitialized()) return;

    MenuContext ctx = MakeContext();
    const core::StrView active_page = ctx.page_id.empty() ? core::StrView{"display"} : core::StrView{ctx.page_id};
    const PageSpec* spec = m_registry.FindPage(active_page);
    const core::StrView active_tab = spec != nullptr ? core::StrView{spec->tab_id} : core::StrView{"display"};

    host.SetBodyClass("theme-neutral", m_settings && m_settings->ui.neutral_theme);
    host.SyncTypedBinding("settings.title", ViewModelValue::Text(Text("title.settings", "Settings")));
    host.SyncTypedBinding("settings.back", ViewModelValue::Text(Text("menu.hint.back", "Back")));
    host.SyncTypedBinding("settings.open", ViewModelValue::Text(Text("menu.hint.open", "Open")));
    host.SyncTypedBinding("settings.compare", ViewModelValue::Text(Text("menu.hint.compare", "Compare")));
    host.SyncTypedBinding("settings.unavailable", ViewModelValue::Text(Text("menu.hint.unavailable", "Unavailable")));
    host.SyncTypedBinding("settings.active_tab", ViewModelValue::Text(active_tab));
    host.SyncTypedBinding("settings.active_page", ViewModelValue::Text(active_page));
    host.SyncTypedBinding("settings.breadcrumb", ViewModelValue::Text(m_registry.Breadcrumb(active_page, ctx, true)));
    host.SyncTypedBinding("settings.can_go_back", ViewModelValue::Bool(m_nav.Depth() > 1u));
    host.SyncTypedBinding("settings.resolution",
                          ViewModelValue::Text(std::format("{}x{}", m_viewport.x, m_viewport.y)));
    host.SyncTypedBinding("settings.backend_name", ViewModelValue::Text(BackendName(m_document_ui_enabled)));
    const core::i32 vol_pct = m_settings != nullptr
                                  ? static_cast<core::i32>(std::lround(m_settings->audio.volume * kFullVolumePercent))
                                  : kFullVolumePercent;
    host.SyncTypedBinding("settings.master_volume",
                          ViewModelValue::Text((m_settings != nullptr && m_settings->audio.muted)
                                                   ? core::Str{"Muted"}
                                                   : std::format("{}%", vol_pct)));
    host.SyncTypedBinding(
        "settings.haptics_enabled",
        ViewModelValue::Text((m_settings != nullptr && m_settings->gameplay.vibration_ui) ? "On" : "Off"));
    host.SyncTypedBinding("settings.ui_scale", ViewModelValue::Text(std::format("{}%", UiScalePercent())));
    host.SyncTypedBinding("settings.high_contrast", ViewModelValue::Bool(HighContrastEnabled()));
    host.SyncTypedBinding("settings.reduced_motion", ViewModelValue::Bool(ReducedMotionEnabled()));
    host.SyncTypedBinding("settings.safe_clamp_16x9", ViewModelValue::Bool(SafeClamp16x9Enabled()));

    const auto tabs = m_registry.Tabs(ctx);
    for (core::usize i = 0u; i < tabs.size(); ++i) {
        const core::Str prefix = std::format("settings.tabs[{}].", i);
        host.SyncTypedBinding(prefix + "id", ViewModelValue::Text(tabs[i]->id));
        host.SyncTypedBinding(prefix + "action", ViewModelValue::Text("tab-" + tabs[i]->id));
        host.SyncTypedBinding(prefix + "title", ViewModelValue::Text(PageRegistry::LocalizedTabTitle(*tabs[i], ctx)));
        host.SyncTypedBinding(prefix + "active", ViewModelValue::Bool(tabs[i]->id == active_tab));
    }
    host.SyncTypedBinding("settings.tabs.size", ViewModelValue::Int(static_cast<core::i64>(tabs.size())));

    SyncSettingsRows(host, m_registry.BuildPage(active_page, ctx));
    SyncQrViewModel(host, active_page);

    for (core::usize i = 0u; i < mods.size(); ++i) {
        const core::Str prefix = std::format("mods[{}].", i);
        host.SyncTypedBinding(prefix + "name", ViewModelValue::Text(mods[i].name));
        host.SyncTypedBinding(prefix + "version", ViewModelValue::Text(mods[i].version));
        host.SyncTypedBinding(
            prefix + "enabled",
            ViewModelValue::Text(mods[i].enabled ? Text("value.on", "Enabled") : Text("value.off", "Disabled")));
    }
    host.SyncTypedBinding("mods.size", ViewModelValue::Int(static_cast<core::i64>(mods.size())));
}

// Row edits are live. Comparing temporarily changes the effective size and
// must never write the old display snapshot over edits on another tab.
void UiSettingsController::EndSizeComparison(settings::DisplayPreviewSession& preview, StudioPreviewCompare& compare) {
    if (!m_previewing_size) return;
    preview = {};
    compare = {};
    m_previewing_size = false;
}

bool UiSettingsController::AdjustValue(const MenuRow& row, core::StrView action,
                                       settings::DisplayPreviewSession& preview, StudioPreviewCompare& compare) {
    if (!row.get || !row.set) return false;
    if (row.IsToggle()) {
        row.set(row.get() == 0 ? 1 : 0);
        return true;
    }
    if (!row.IsEditableValue()) return false;
    const auto step = std::max(1, row.step);
    const auto current = row.get();
    if (action == "settings-row-dec")
        row.set(std::max(row.min_value, current - step));
    else if (action == "settings-row-activate" && current + step > row.max_value)
        row.set(row.min_value);
    else
        row.set(std::min(row.max_value, current + step));
    if (m_previewing_size && m_settings) {
        preview.ApplyPresetInstant(*m_settings);
        preview.SetCompareHeld(false);
        compare = {};
    }
    return true;
}

void UiSettingsController::ActivateRow(const OverlayAction& action, settings::DisplayPreviewSession& preview,
                                       StudioPreviewCompare& compare, SettingsActionResult& result) {
    core::usize index{};
    const auto* end = action.value.data() + action.value.size();
    const auto parsed = std::from_chars(action.value.data(), end, index);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return;
    auto ctx = MakeContext();
    const auto page = m_registry.BuildPage(ctx.page_id, ctx);
    if (index >= page.rows.size()) return;
    const auto& row = page.rows[index];
    result.handled = true;
    if (!row.enabled) return;
    if (row.IsLink()) {
        if (m_registry.FindPage(row.link_page)) m_nav.Push(row.link_page);
        return;
    }
    const bool comparing = row.id == "preview-compare";
    if ((row.id == "row_ui_scale" || comparing) && m_settings && !preview.Active()) {
        preview.Begin(*m_settings, m_viewport);
        compare = {};
        m_previewing_size = true;
    }
    if (comparing) {
        compare.SetMode(StudioCompareMode::Blink);
        compare.ToggleBlink();
        preview.SetCompareHeld(compare.BlinkShowingB());
        result.settings_changed = true;
    } else if (row.run) {
        row.run();
        result.settings_changed = true;
    } else {
        result.settings_changed = AdjustValue(row, action.action_id, preview, compare);
    }
    result.backend_toggled = result.document_ui_enabled != m_document_ui_enabled;
    result.document_ui_enabled = m_document_ui_enabled;
}

SettingsActionResult UiSettingsController::HandleAction(const OverlayAction& action,
                                                        settings::DisplayPreviewSession& preview,
                                                        StudioPreviewCompare& compare, core::UVec2 viewport) {
    SettingsActionResult res{.document_ui_enabled = m_document_ui_enabled};
    if (!m_initialized) return res;
    m_viewport = viewport;

    const core::StrView id = action.action_id;
    if (id.starts_with("tab-") || id == "settings-back" || id == "settings-close" || id == "system-accessibility") {
        res.settings_changed = m_previewing_size && preview.CompareHeld();
        EndSizeComparison(preview, compare);
    }
    if (id.starts_with("tab-")) {
        const auto tab = id.substr(core::StrView{"tab-"}.size());
        SelectTab(tab == "gameplay" ? "controls" : tab);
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
        if (m_settings) m_settings->ui.safe_clamp_16x9 = !SafeClamp16x9Enabled();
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
        if (m_settings) m_settings->ui.high_contrast = !HighContrastEnabled();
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
        ActivateRow(action, preview, compare, res);
    }

    return res;
}

} // namespace client::ui
