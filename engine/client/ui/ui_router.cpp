#include <engine/client/ui/overlay_host.hpp>
#include <engine/client/ui/ui_router.hpp>

#include <algorithm>
#include <utility>

namespace client::ui {

UiRouter::ScreenState* UiRouter::FindState(core::StrView id) noexcept {
    for (ScreenState& st : m_states) {
        if (st.id == id) return &st;
    }
    return nullptr;
}

const UiRouter::ScreenState* UiRouter::FindState(core::StrView id) const noexcept {
    for (const ScreenState& st : m_states) {
        if (st.id == id) return &st;
    }
    return nullptr;
}

UiRouter::ScreenState& UiRouter::EnsureState(core::StrView id) {
    if (ScreenState* existing = FindState(id)) return *existing;
    m_states.push_back(ScreenState{.id = core::Str{id}});
    return m_states.back();
}

ScreenDescriptor UiRouter::ResolveDescriptor(core::StrView id) const {
    if (m_registry != nullptr) {
        if (const ScreenDescriptor* d = m_registry->Find(id)) return *d;
    }
    ScreenDescriptor fallback{};
    fallback.id = core::Str{id};
    fallback.document_path = "ui/screens/" + fallback.id + ".rml";
    fallback.screen_bit = OverlayScreenMask(id);
    if (id == "settings_and_mods" || id == "camp_menu" || id == "shop_menu" || id == "save_browser") {
        fallback.band = OverlayBand::Menus;
        fallback.role = ScreenRole::FullscreenMenu;
        fallback.input_mode = InputRoutingMode::UiOnly;
        fallback.pause_world_input = (id == "settings_and_mods");
        fallback.cancel_closes = (id == "settings_and_mods");
    } else if (id == "dialogue_overlay") {
        fallback.band = OverlayBand::Dialogue;
        fallback.role = ScreenRole::Overlay;
        fallback.input_mode = InputRoutingMode::GameAndUi;
    } else if (id == "mod_widgets") {
        fallback.band = OverlayBand::ModWidgets;
        fallback.role = ScreenRole::Overlay;
        fallback.input_mode = InputRoutingMode::GameAndUi;
    } else {
        fallback.band = OverlayBand::BaseHud;
        fallback.role = ScreenRole::Hud;
        fallback.input_mode = InputRoutingMode::GameAndUi;
    }
    return fallback;
}

bool UiRouter::PushScreen(core::StrView id) {
    if (id.empty()) return false;
    const ScreenDescriptor desc = ResolveDescriptor(id);
    ScreenState& st = EnsureState(id);
    st.active = true;
    if (desc.focus_policy == FocusRestorePolicy::ResetToDefault) {
        st.last_focused_element.clear();
    }
    const bool blocks = (desc.input_mode == InputRoutingMode::UiOnly) || desc.pause_world_input;
    return m_stack.PushOverlay(OverlayEntry{
        .id = desc.id,
        .band = desc.band,
        .owner_pack_id = desc.owner_pack_id,
        .generation = desc.generation,
        .suborder = 0,
        .visible = true,
        .blocks_lower_input = blocks,
    });
}

bool UiRouter::PopScreen(core::StrView id) {
    if (id.empty()) return false;
    if (ScreenState* st = FindState(id)) st->active = false;
    return m_stack.RemoveOverlay(id);
}

core::Opt<core::Str> UiRouter::PopTopCancelable() {
    const auto entries = m_stack.Entries();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (!it->visible) continue;
        const ScreenDescriptor desc = ResolveDescriptor(it->id);
        if (!desc.cancel_closes) continue;
        core::Str popped = it->id;
        (void)PopScreen(popped);
        return popped;
    }
    return std::nullopt;
}

bool UiRouter::ActivateExclusiveInBand(OverlayBand band, core::StrView id) {
    std::vector<core::Str> to_remove;
    for (const OverlayEntry& entry : m_stack.Entries()) {
        if (entry.band == band && entry.id != id) {
            to_remove.push_back(entry.id);
        }
    }
    for (const core::Str& old_id : to_remove) {
        (void)PopScreen(old_id);
    }
    if (id.empty()) return true;
    return PushScreen(id);
}

bool UiRouter::SetScreenActive(core::StrView id, bool active) {
    return active ? PushScreen(id) : PopScreen(id);
}

core::usize UiRouter::RemoveByOwner(core::u32 owner_pack_id, core::u64 generation) {
    const core::usize removed = m_stack.RemoveByOwner(owner_pack_id, generation);
    for (ScreenState& st : m_states) {
        if (st.active && m_stack.Find(st.id) == nullptr) st.active = false;
    }
    return removed;
}

void UiRouter::Clear() noexcept {
    m_stack.Clear();
    m_states.clear();
    m_last_top_focused_screen.clear();
}

void UiRouter::RecordFocus(core::StrView screen_id, core::StrView element_id) {
    if (screen_id.empty() || element_id.empty()) return;
    EnsureState(screen_id).last_focused_element.assign(element_id);
}

core::StrView UiRouter::DesiredFocusElement(core::StrView screen_id) const noexcept {
    const ScreenDescriptor desc = ResolveDescriptor(screen_id);
    if (desc.focus_policy == FocusRestorePolicy::RememberLast) {
        if (const ScreenState* st = FindState(screen_id); st != nullptr && !st->last_focused_element.empty()) {
            return st->last_focused_element;
        }
    }
    if (m_registry != nullptr) {
        if (const ScreenDescriptor* d = m_registry->Find(screen_id); d != nullptr && !d->default_focus_id.empty()) {
            return d->default_focus_id;
        }
    }
    return {};
}

bool UiRouter::IsScreenActive(core::StrView id) const noexcept {
    const OverlayEntry* e = m_stack.Find(id);
    return e != nullptr && e->visible;
}

UiInputDecision UiRouter::EvaluateInputRouting() const noexcept {
    UiInputDecision decision{};
    const auto entries = m_stack.Entries();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (!it->visible) continue;
        const ScreenDescriptor desc = ResolveDescriptor(it->id);
        if (decision.focused_screen_id.empty() && desc.input_mode != InputRoutingMode::GameOnly) {
            decision.focused_screen_id = it->id;
            decision.mode = desc.input_mode;
            decision.cancel_pops_top = desc.cancel_closes;
        }
        if (desc.input_mode == InputRoutingMode::UiOnly || desc.pause_world_input) {
            decision.mode = InputRoutingMode::UiOnly;
            decision.focused_screen_id = it->id;
            decision.consume_gameplay_input = true;
            decision.allow_pointer = true;
            decision.cancel_pops_top = desc.cancel_closes;
            return decision;
        }
        if (desc.input_mode == InputRoutingMode::GameAndUi) {
            decision.allow_pointer = true;
        }
    }
    return decision;
}

core::u32 UiRouter::ComputeReplacedScreensMask() const noexcept {
    core::u32 mask = 0u;
    for (const OverlayEntry& entry : m_stack.Entries()) {
        if (!entry.visible) continue;
        const ScreenDescriptor desc = ResolveDescriptor(entry.id);
        if (desc.screen_bit != 0u) {
            mask |= desc.screen_bit;
        }
    }
    return mask;
}

void UiRouter::SyncToHost(IOverlayHost& host) {
    if (!host.IsInitialized()) return;

    // Record live focus on currently active top screen before changing visibility.
    if (!m_last_top_focused_screen.empty() && IsScreenActive(m_last_top_focused_screen)) {
        const core::Str focused = host.FocusedElementId(m_last_top_focused_screen);
        if (!focused.empty()) RecordFocus(m_last_top_focused_screen, focused);
    }

    // Hide inactive tracked screens and show active ones.
    for (const ScreenState& st : m_states) {
        host.SetScreenVisible(st.id, st.active);
    }

    const UiInputDecision routing = EvaluateInputRouting();
    if (!routing.focused_screen_id.empty() && routing.focused_screen_id != m_last_top_focused_screen) {
        const core::StrView desired = DesiredFocusElement(routing.focused_screen_id);
        if (!desired.empty()) {
            (void)host.SetFocus(routing.focused_screen_id, desired);
        }
        m_last_top_focused_screen.assign(routing.focused_screen_id);
    } else if (routing.focused_screen_id.empty()) {
        m_last_top_focused_screen.clear();
    }
}

} // namespace client::ui
