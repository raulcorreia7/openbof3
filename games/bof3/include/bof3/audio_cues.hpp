#pragma once

// Typed, SDL-free audio cue events and bounded ring buffer for hosts and tests.

#include <bof3/types.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/event_bus.hpp>

#include <array>

namespace bof3 {

inline constexpr usize kAudioCueRingCapacity = 32u;

enum class AudioCueKind : u8 {
    None = 0,
    DialogueOpen,
    DialogueAdvance,
    DialogueChoice,
    DialogueClose,
    MenuCursor,
    MenuConfirm,
    MenuCancel,
    MenuTab,
    ShopBuy,
    ShopSell,
    ShopInsufficient,
    InnRest,
    InnFanfare,
    CampOpen,
    CampRest,
    SaveSucceeded,
    LoadSucceeded,
    SaveLoadFailed,
    GameOver,
    BattleStart,
    BattleVictory,
    DoorWarp,
    AreaLoaded,
    MovieSkip,
    CritHit,
};

inline constexpr usize kAudioCueKindCount = static_cast<usize>(AudioCueKind::CritHit) + 1u;

enum class AudioCueChannel : u8 {
    Ui = 0,
    Dialogue,
    Economy,
    Fanfare,
    System,
};

struct AudioCueEvent {
    AudioCueKind kind = AudioCueKind::None;
    AudioCueChannel channel = AudioCueChannel::Ui;
    u32 tag = 0u;

    constexpr bool operator==(const AudioCueEvent&) const noexcept = default;
};

struct AudioCueMeta {
    core::StrView name;
    AudioCueChannel channel;
};

inline constexpr std::array<AudioCueMeta, kAudioCueKindCount> kAudioCueTable{{
    {"none", AudioCueChannel::Ui},
    {"dialogue_open", AudioCueChannel::Dialogue},
    {"dialogue_advance", AudioCueChannel::Dialogue},
    {"dialogue_choice", AudioCueChannel::Dialogue},
    {"dialogue_close", AudioCueChannel::Dialogue},
    {"menu_cursor", AudioCueChannel::Ui},
    {"menu_confirm", AudioCueChannel::Ui},
    {"menu_cancel", AudioCueChannel::Ui},
    {"menu_tab", AudioCueChannel::Ui},
    {"shop_buy", AudioCueChannel::Economy},
    {"shop_sell", AudioCueChannel::Economy},
    {"shop_insufficient", AudioCueChannel::Economy},
    {"inn_rest", AudioCueChannel::Fanfare},
    {"inn_fanfare", AudioCueChannel::Fanfare},
    {"camp_open", AudioCueChannel::Ui},
    {"camp_rest", AudioCueChannel::Fanfare},
    {"save_succeeded", AudioCueChannel::System},
    {"load_succeeded", AudioCueChannel::System},
    {"save_load_failed", AudioCueChannel::System},
    {"game_over", AudioCueChannel::System},
    {"battle_start", AudioCueChannel::Fanfare},
    {"battle_victory", AudioCueChannel::Fanfare},
    {"door_warp", AudioCueChannel::System},
    {"area_loaded", AudioCueChannel::System},
    {"movie_skip", AudioCueChannel::System},
    {"crit_hit", AudioCueChannel::Fanfare},
}};

[[nodiscard]] constexpr core::StrView AudioCueName(AudioCueKind kind) noexcept {
    const auto idx = static_cast<usize>(kind);
    return idx < kAudioCueTable.size() ? kAudioCueTable[idx].name : core::StrView{"none"};
}

[[nodiscard]] constexpr AudioCueChannel AudioCueDefaultChannel(AudioCueKind kind) noexcept {
    const auto idx = static_cast<usize>(kind);
    return idx < kAudioCueTable.size() ? kAudioCueTable[idx].channel : AudioCueChannel::Ui;
}

// Fixed-capacity, allocation-free ring buffer allowing hosts and tests to consume cues without SDL3.
class AudioCueRing {
public:
    AudioCueRing() noexcept = default;

    void Push(const AudioCueEvent& ev) noexcept {
        if (m_count == kAudioCueRingCapacity) {
            m_head = (m_head + 1u) % kAudioCueRingCapacity;
            ++m_overflow_count;
        } else {
            ++m_count;
        }
        m_entries[(m_head + m_count - 1u) % kAudioCueRingCapacity] = ev;
        ++m_total_pushed;
    }

    [[nodiscard]] bool Pop(AudioCueEvent& out) noexcept {
        if (m_count == 0u) return false;
        out = m_entries[m_head];
        m_head = (m_head + 1u) % kAudioCueRingCapacity;
        --m_count;
        return true;
    }

    [[nodiscard]] bool PeekLast(AudioCueEvent& out) const noexcept {
        if (m_count == 0u) return false;
        out = m_entries[(m_head + m_count - 1u) % kAudioCueRingCapacity];
        return true;
    }

    [[nodiscard]] bool Contains(AudioCueKind kind) const noexcept {
        for (usize i = 0u; i < m_count; ++i) {
            if (m_entries[(m_head + i) % kAudioCueRingCapacity].kind == kind) return true;
        }
        return false;
    }

    void Clear() noexcept {
        m_head = 0u;
        m_count = 0u;
    }

    void DrainTo(sim::EventBus& bus) {
        AudioCueEvent ev{};
        while (Pop(ev)) bus.Emit<AudioCueEvent>(ev);
    }

    [[nodiscard]] usize Size() const noexcept { return m_count; }
    [[nodiscard]] bool Empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] u64 TotalPushed() const noexcept { return m_total_pushed; }
    [[nodiscard]] u64 OverflowCount() const noexcept { return m_overflow_count; }

private:
    std::array<AudioCueEvent, kAudioCueRingCapacity> m_entries{};
    usize m_head = 0u;
    usize m_count = 0u;
    u64 m_total_pushed = 0u;
    u64 m_overflow_count = 0u;
};

inline void EmitAudioCue(sim::EventBus* bus, AudioCueRing* ring, AudioCueKind kind, u32 tag = 0u) {
    if (kind == AudioCueKind::None) return;
    const AudioCueEvent ev{.kind = kind, .channel = AudioCueDefaultChannel(kind), .tag = tag};
    if (ring != nullptr) ring->Push(ev);
    if (bus != nullptr) bus->Emit<AudioCueEvent>(ev);
}

} // namespace bof3
