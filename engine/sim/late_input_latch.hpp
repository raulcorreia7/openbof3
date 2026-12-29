#pragma once

#include <engine/sim/host_bridge.hpp>

#include <atomic>

namespace sim {

// Lock-free atomic late-latch input buffer preserving short taps, repeats, analog sticks, and triggers
// across decoupled presentation / simulation cadences.
class LateInputLatch {
public:
    void Publish(u32 held_mask, u32 pressed_mask, f32 move_x = 0.0f, f32 move_y = 0.0f, u32 repeated_mask = 0u,
                 f32 look_x = 0.0f, f32 look_y = 0.0f, f32 trigger_l = 0.0f, f32 trigger_r = 0.0f) noexcept {
        m_held.store(held_mask, std::memory_order_release);
        m_move_x.store(move_x, std::memory_order_release);
        m_move_y.store(move_y, std::memory_order_release);
        m_look_x.store(look_x, std::memory_order_release);
        m_look_y.store(look_y, std::memory_order_release);
        m_trigger_l.store(trigger_l, std::memory_order_release);
        m_trigger_r.store(trigger_r, std::memory_order_release);
        if (pressed_mask != 0u) {
            m_pressed_accum.fetch_or(pressed_mask, std::memory_order_acq_rel);
        }
        if (repeated_mask != 0u) {
            m_repeated_accum.fetch_or(repeated_mask, std::memory_order_acq_rel);
        }
    }

    [[nodiscard]] InputSnapshot Latch(bool enabled, InputSnapshot deterministic_fallback = {}) noexcept {
        if (!enabled) return deterministic_fallback;
        InputSnapshot snap{};
        snap.held_mask = m_held.load(std::memory_order_acquire);
        snap.pressed_mask = m_pressed_accum.exchange(0u, std::memory_order_acq_rel);
        snap.repeated_mask = m_repeated_accum.exchange(0u, std::memory_order_acq_rel);
        snap.move_x = m_move_x.load(std::memory_order_acquire);
        snap.move_y = m_move_y.load(std::memory_order_acquire);
        snap.look_x = m_look_x.load(std::memory_order_acquire);
        snap.look_y = m_look_y.load(std::memory_order_acquire);
        snap.trigger_l = m_trigger_l.load(std::memory_order_acquire);
        snap.trigger_r = m_trigger_r.load(std::memory_order_acquire);
        return snap;
    }

    void clear() noexcept {
        m_held.store(0u, std::memory_order_release);
        m_pressed_accum.store(0u, std::memory_order_release);
        m_repeated_accum.store(0u, std::memory_order_release);
        m_move_x.store(0.0f, std::memory_order_release);
        m_move_y.store(0.0f, std::memory_order_release);
        m_look_x.store(0.0f, std::memory_order_release);
        m_look_y.store(0.0f, std::memory_order_release);
        m_trigger_l.store(0.0f, std::memory_order_release);
        m_trigger_r.store(0.0f, std::memory_order_release);
    }

private:
    std::atomic<u32> m_held{0u};
    std::atomic<u32> m_pressed_accum{0u};
    std::atomic<u32> m_repeated_accum{0u};
    std::atomic<f32> m_move_x{0.0f};
    std::atomic<f32> m_move_y{0.0f};
    std::atomic<f32> m_look_x{0.0f};
    std::atomic<f32> m_look_y{0.0f};
    std::atomic<f32> m_trigger_l{0.0f};
    std::atomic<f32> m_trigger_r{0.0f};
};

} // namespace sim
