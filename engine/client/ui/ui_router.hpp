#pragma once

// CommonUI-style activatable UI layer router unifying OverlayStack (7 bands),
// ScreenRegistry, focus memory restoration, and deterministic input routing.

#include <engine/client/ui/overlay_stack.hpp>
#include <engine/client/ui/ui_screen_registry.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace client {
class IOverlayHost;
} // namespace client

namespace client::ui {

struct UiInputDecision {
    InputRoutingMode mode = InputRoutingMode::GameOnly;
    core::StrView focused_screen_id{};
    bool consume_gameplay_input = false;
    bool allow_pointer = false;
    bool cancel_pops_top = false;
};

class UiRouter {
public:
    void BindRegistry(const ScreenRegistry* registry) noexcept { m_registry = registry; }

    bool PushScreen(core::StrView id);
    bool PopScreen(core::StrView id);
    core::Opt<core::Str> PopTopCancelable();
    bool ActivateExclusiveInBand(OverlayBand band, core::StrView id);
    bool SetScreenActive(core::StrView id, bool active);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    void Clear() noexcept;

    void RecordFocus(core::StrView screen_id, core::StrView element_id);
    [[nodiscard]] core::StrView DesiredFocusElement(core::StrView screen_id) const noexcept;

    [[nodiscard]] bool IsScreenActive(core::StrView id) const noexcept;
    [[nodiscard]] UiInputDecision EvaluateInputRouting() const noexcept;
    [[nodiscard]] core::u32 ComputeReplacedScreensMask() const noexcept;

    void SyncToHost(IOverlayHost& host);

    [[nodiscard]] const OverlayStack& Stack() const noexcept { return m_stack; }
    [[nodiscard]] OverlayStack& Stack() noexcept { return m_stack; }

private:
    struct ScreenState {
        core::Str id{};
        core::Str last_focused_element{};
        bool active = false;
    };

    [[nodiscard]] ScreenState* FindState(core::StrView id) noexcept;
    [[nodiscard]] const ScreenState* FindState(core::StrView id) const noexcept;
    [[nodiscard]] ScreenState& EnsureState(core::StrView id);
    [[nodiscard]] ScreenDescriptor ResolveDescriptor(core::StrView id) const;

    const ScreenRegistry* m_registry = nullptr;
    OverlayStack m_stack{};
    std::vector<ScreenState> m_states{};
    core::Str m_last_top_focused_screen{};
};

} // namespace client::ui
