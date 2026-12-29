#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <type_traits>
#include <vector>

namespace sim {

struct ModGuiAction {
    core::u64 element_id = 0u;
    core::u32 action_kind = 0u;
    core::i32 value_i32 = 0;
    core::u32 flags = 0u;

    [[nodiscard]] constexpr bool operator==(const ModGuiAction&) const noexcept = default;
};

static_assert(std::is_trivially_copyable_v<ModGuiAction>);

struct CanonicalInputFrame {
    static constexpr core::usize kMaxGuiActions = 8u;
    static constexpr core::i16 kAxisScale = 32767;
    static constexpr core::f32 kAxisScaleF32 = 32767.0f;

    core::u64 tick = 0u;
    core::u32 peer_mask = 1u;
    core::u32 held_mask = 0u;
    core::u32 pressed_edges = 0u;
    core::i16 move_x = 0;
    core::i16 move_y = 0;
    core::i16 cam_yaw = 0;
    core::i16 cam_pitch = 0;
    core::u8 repeat_phase = 0u;
    core::u8 gui_action_count = 0u;
    std::array<ModGuiAction, kMaxGuiActions> gui_actions{};

    [[nodiscard]] static core::i16 QuantizeAxis(core::f32 value) noexcept;

    [[nodiscard]] static constexpr core::f32 DequantizeAxis(core::i16 quantized) noexcept {
        const core::i32 raw = static_cast<core::i32>(quantized);
        const core::i32 lo = -static_cast<core::i32>(kAxisScale);
        const core::i32 hi = static_cast<core::i32>(kAxisScale);
        const core::i32 clamped = raw < lo ? lo : (raw > hi ? hi : raw);
        return static_cast<core::f32>(clamped) / kAxisScaleF32;
    }

    [[nodiscard]] constexpr bool PushGuiAction(const ModGuiAction& action) noexcept {
        if (gui_action_count >= kMaxGuiActions) return false;
        gui_actions[gui_action_count++] = action;
        return true;
    }

    [[nodiscard]] constexpr core::Span<const ModGuiAction> GuiActions() const noexcept {
        const core::usize count =
            gui_action_count <= kMaxGuiActions ? static_cast<core::usize>(gui_action_count) : kMaxGuiActions;
        return {gui_actions.data(), count};
    }

    [[nodiscard]] constexpr bool operator==(const CanonicalInputFrame&) const noexcept = default;
};

static_assert(std::is_trivially_copyable_v<CanonicalInputFrame>);

void EncodeInputFrame(const CanonicalInputFrame& frame, std::vector<core::byte>& out);
[[nodiscard]] bool DecodeInputFrame(core::ByteSpan encoded, CanonicalInputFrame& out) noexcept;

} // namespace sim
