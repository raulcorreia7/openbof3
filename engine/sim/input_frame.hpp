#pragma once

// Canonical deterministic per-tick input frame for fixed-step simulation,
// rollback replay, and lockstep synchronization.

#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

    [[nodiscard]] static core::i16 QuantizeAxis(core::f32 value) noexcept {
        if (!std::isfinite(value)) return 0;
        const core::f32 clamped = std::clamp(value, -1.0f, 1.0f);
        const core::i64 rounded = static_cast<core::i64>(std::llround(clamped * kAxisScaleF32));
        return static_cast<core::i16>(
            std::clamp<core::i64>(rounded, -static_cast<core::i64>(kAxisScale), static_cast<core::i64>(kAxisScale)));
    }

    [[nodiscard]] static constexpr core::f32 DequantizeAxis(core::i16 quantized) noexcept {
        const core::i32 clamped = std::clamp<core::i32>(
            static_cast<core::i32>(quantized), -static_cast<core::i32>(kAxisScale), static_cast<core::i32>(kAxisScale));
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

inline void EncodeInputFrame(const CanonicalInputFrame& frame, std::vector<core::byte>& out) {
    core::AppendLe(out, frame.tick);
    core::AppendLe(out, frame.peer_mask);
    core::AppendLe(out, frame.held_mask);
    core::AppendLe(out, frame.pressed_edges);
    core::AppendLe(out, static_cast<core::u16>(frame.move_x));
    core::AppendLe(out, static_cast<core::u16>(frame.move_y));
    core::AppendLe(out, static_cast<core::u16>(frame.cam_yaw));
    core::AppendLe(out, static_cast<core::u16>(frame.cam_pitch));
    core::AppendLe(out, frame.repeat_phase);
    const auto actions = frame.GuiActions();
    core::AppendLe(out, static_cast<core::u8>(actions.size()));
    for (const ModGuiAction& act : actions) {
        core::AppendLe(out, act.element_id);
        core::AppendLe(out, act.action_kind);
        core::AppendLe(out, static_cast<core::u32>(act.value_i32));
        core::AppendLe(out, act.flags);
    }
}

[[nodiscard]] inline bool DecodeInputFrame(core::ByteSpan encoded, CanonicalInputFrame& out) noexcept {
    core::ByteReader reader(encoded);
    const auto tick = reader.Le<core::u64>();
    const auto peer_mask = reader.Le<core::u32>();
    const auto held_mask = reader.Le<core::u32>();
    const auto pressed_edges = reader.Le<core::u32>();
    const auto move_x = reader.Le<core::u16>();
    const auto move_y = reader.Le<core::u16>();
    const auto cam_yaw = reader.Le<core::u16>();
    const auto cam_pitch = reader.Le<core::u16>();
    const auto repeat_phase = reader.Le<core::u8>();
    const auto action_count = reader.Le<core::u8>();
    if (!tick || !peer_mask || !held_mask || !pressed_edges || !move_x || !move_y || !cam_yaw || !cam_pitch ||
        !repeat_phase || !action_count || *action_count > CanonicalInputFrame::kMaxGuiActions) {
        return false;
    }

    CanonicalInputFrame parsed{};
    parsed.tick = *tick;
    parsed.peer_mask = *peer_mask;
    parsed.held_mask = *held_mask;
    parsed.pressed_edges = *pressed_edges;
    parsed.move_x = static_cast<core::i16>(*move_x);
    parsed.move_y = static_cast<core::i16>(*move_y);
    parsed.cam_yaw = static_cast<core::i16>(*cam_yaw);
    parsed.cam_pitch = static_cast<core::i16>(*cam_pitch);
    parsed.repeat_phase = *repeat_phase;

    for (core::u8 i = 0u; i < *action_count; ++i) {
        const auto elem = reader.Le<core::u64>();
        const auto kind = reader.Le<core::u32>();
        const auto val = reader.Le<core::u32>();
        const auto flags = reader.Le<core::u32>();
        if (!elem || !kind || !val || !flags) return false;
        (void)parsed.PushGuiAction(ModGuiAction{
            .element_id = *elem,
            .action_kind = *kind,
            .value_i32 = static_cast<core::i32>(*val),
            .flags = *flags,
        });
    }
    if (reader.Remaining() != 0u) return false;
    out = parsed;
    return true;
}

} // namespace sim
