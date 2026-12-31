#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <utility>

namespace client::ui {
namespace {

[[nodiscard]] bool IsSafeScreenId(core::StrView id) noexcept {
    return !id.empty() && id.find_first_of(R"(/\:)") == core::StrView::npos && !id.contains("..");
}

[[nodiscard]] bool IsSafeDocumentPath(core::StrView path) noexcept {
    if (path.empty() || path.front() == '/' || path.front() == '\\') return false;
    if (path.find('\0') != core::StrView::npos || path.find('\\') != core::StrView::npos) return false;
    if (path.size() >= 2u && path[1] == ':') return false;
    return !path.contains("..");
}

[[nodiscard]] OverlayBand ParseBand(core::StrView text) noexcept {
    if (text == "base_hud" || text == "hud") return OverlayBand::BaseHud;
    if (text == "world_prompts" || text == "prompts") return OverlayBand::WorldPrompts;
    if (text == "dialogue") return OverlayBand::Dialogue;
    if (text == "menus" || text == "menu") return OverlayBand::Menus;
    if (text == "mod_widgets" || text == "widgets") return OverlayBand::ModWidgets;
    if (text == "toasts") return OverlayBand::Toasts;
    if (text == "dev_tools" || text == "dev") return OverlayBand::DevTools;
    return OverlayBand::BaseHud;
}

[[nodiscard]] ScreenRole ParseRole(core::StrView text) noexcept {
    if (text == "overlay") return ScreenRole::Overlay;
    if (text == "modal") return ScreenRole::Modal;
    if (text == "fullscreen_menu" || text == "menu") return ScreenRole::FullscreenMenu;
    if (text == "system") return ScreenRole::System;
    return ScreenRole::Hud;
}

[[nodiscard]] InputRoutingMode ParseInputMode(core::StrView text) noexcept {
    if (text == "game_and_ui" || text == "shared") return InputRoutingMode::GameAndUi;
    if (text == "ui_only" || text == "modal") return InputRoutingMode::UiOnly;
    return InputRoutingMode::GameOnly;
}

[[nodiscard]] NativeUiPolicy ParseNativePolicy(core::StrView text) noexcept {
    if (text == "replace" || text == "replace_native_ui") return NativeUiPolicy::ReplaceNativeUi;
    return NativeUiPolicy::Coexist;
}

[[nodiscard]] FocusRestorePolicy ParseFocusPolicy(core::StrView text) noexcept {
    if (text == "reset" || text == "reset_to_default") return FocusRestorePolicy::ResetToDefault;
    return FocusRestorePolicy::RememberLast;
}

} // namespace

bool ScreenRegistry::Register(ScreenDescriptor desc) {
    if (!IsSafeScreenId(desc.id)) return false;
    if (desc.document_path.empty()) {
        desc.document_path = "ui/screens/" + desc.id + ".rml";
    }
    if (!IsSafeDocumentPath(desc.document_path)) return false;
    for (ScreenDescriptor& existing : m_screens) {
        if (existing.id == desc.id) {
            existing = std::move(desc);
            return true;
        }
    }
    m_screens.push_back(std::move(desc));
    return true;
}

bool ScreenRegistry::Unregister(core::StrView id) {
    const core::usize erased = std::erase_if(m_screens, [id](const ScreenDescriptor& d) { return d.id == id; });
    return erased > 0u;
}

core::usize ScreenRegistry::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    return std::erase_if(m_screens, [owner_pack_id, generation](const ScreenDescriptor& d) {
        return d.owner_pack_id == owner_pack_id && d.generation == generation;
    });
}

void ScreenRegistry::Clear() noexcept {
    m_screens.clear();
}

bool ScreenRegistry::LoadManifestToml(core::StrView toml_text, core::u32 owner_pack_id, core::u64 generation,
                                      core::Str* out_error) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        if (out_error != nullptr) *out_error = parsed.error();
        return false;
    }
    const core::toml::Array* arr = parsed->GetArray("screens");
    if (arr == nullptr) {
        if (out_error != nullptr) *out_error = "missing [[screens]] array";
        return false;
    }
    bool loaded_any = false;
    for (const core::toml::Value& item : *arr) {
        const core::toml::Table* tbl = item.AsTable();
        if (tbl == nullptr) continue;
        const auto id = tbl->GetString("id");
        if (!id.has_value() || !IsSafeScreenId(*id)) {
            if (out_error != nullptr) *out_error = "invalid or missing screen id";
            return false;
        }
        ScreenDescriptor desc{};
        desc.id = core::Str{*id};
        if (const auto doc = tbl->GetString("document")) desc.document_path = core::Str{*doc};
        if (!desc.document_path.empty() && !IsSafeDocumentPath(desc.document_path)) {
            if (out_error != nullptr) *out_error = "unsafe screen document path: " + desc.document_path;
            return false;
        }
        if (const auto band = tbl->GetString("band")) desc.band = ParseBand(*band);
        if (const auto role = tbl->GetString("role")) desc.role = ParseRole(*role);
        if (const auto input = tbl->GetString("input_mode")) desc.input_mode = ParseInputMode(*input);
        if (const auto native_pol = tbl->GetString("native_policy")) {
            desc.native_policy = ParseNativePolicy(*native_pol);
        }
        if (const auto focus_pol = tbl->GetString("focus_policy")) desc.focus_policy = ParseFocusPolicy(*focus_pol);
        if (const auto def_focus = tbl->GetString("default_focus_id")) desc.default_focus_id = core::Str{*def_focus};
        if (const auto bit_idx = tbl->GetI64("screen_bit"); bit_idx.has_value() && *bit_idx >= 0 && *bit_idx < 32) {
            desc.screen_bit = core::u32{1u} << static_cast<core::u32>(*bit_idx);
        } else {
            desc.screen_bit = OverlayScreenMask(desc.id);
        }
        if (const auto pause = tbl->GetBool("pause_world_input")) desc.pause_world_input = *pause;
        if (const auto cancel = tbl->GetBool("cancel_closes")) desc.cancel_closes = *cancel;
        desc.owner_pack_id = owner_pack_id;
        desc.generation = generation;
        if (!Register(std::move(desc))) {
            if (out_error != nullptr) *out_error = "failed to register screen";
            return false;
        }
        loaded_any = true;
    }
    return loaded_any;
}

const ScreenDescriptor* ScreenRegistry::Find(core::StrView id) const noexcept {
    for (const ScreenDescriptor& d : m_screens) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

const ScreenDescriptor* ScreenRegistry::FindByDocumentPath(core::StrView path) const noexcept {
    for (const ScreenDescriptor& d : m_screens) {
        if (d.document_path == path) return &d;
    }
    return nullptr;
}

core::u32 ScreenRegistry::MaskForScreen(core::StrView id) const noexcept {
    if (const ScreenDescriptor* d = Find(id); d != nullptr && d->screen_bit != 0u) {
        return d->screen_bit;
    }
    return OverlayScreenMask(id);
}

} // namespace client::ui
