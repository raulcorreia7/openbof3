#pragma once

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <span>

namespace bof3 {

// Rules for an imported record. The adapter owns the file layout and supplies
// the payload with its stored checksum field cleared.
struct SaveRecord {
    enum class Sound : std::uint8_t { Corrupt, Stereo, Mono };
    enum class Restore : std::uint8_t { Wait, SavedControls, DefaultControls };

    [[nodiscard]] static constexpr std::uint16_t checksum(std::span<const std::uint8_t> payload) noexcept {
        return static_cast<std::uint16_t>(std::accumulate(payload.begin(), payload.end(), std::uint32_t{}));
    }

    [[nodiscard]] static constexpr Sound verify_payload(std::span<const std::uint8_t> payload, std::uint16_t stored,
                                                        bool mono) noexcept {
        if (checksum(payload) != stored) return Sound::Corrupt;
        return mono ? Sound::Mono : Sound::Stereo;
    }

    // The last fade tick still waits. Start held on the restore tick affects
    // the next read, since controls are selected before the window redraw.
    [[nodiscard]] static constexpr Restore restore_controls(unsigned remaining, bool reset) noexcept {
        if (remaining) return Restore::Wait;
        return reset ? Restore::DefaultControls : Restore::SavedControls;
    }

    struct Summary {
        std::span<std::uint8_t> name;
        std::span<std::uint8_t> portraits;
    };

    // Save names use NUL padding. Rei has an alternate portrait in all but
    // two character archives, independently of his field position.
    static constexpr void original_summary(Summary summary, unsigned archive) noexcept {
        std::ranges::fill(std::ranges::find(summary.name, 0), summary.name.end(), 0);
        constexpr std::uint8_t rei = 4;
        constexpr std::uint8_t alternate = 11;
        if (archive != 5 && archive != 12) std::ranges::replace(summary.portraits, rei, alternate);
    }

    struct Slot {
        std::uint16_t checksum;
        bool append;
    };

    [[nodiscard]] static constexpr Slot build(std::span<const std::uint8_t> payload, unsigned row,
                                              unsigned count) noexcept {
        return {checksum(payload), row == count};
    }

    decltype(&original_summary) summarize{original_summary};
    decltype(&verify_payload) verify{verify_payload};
    decltype(&restore_controls) restore{restore_controls};
    unsigned confirmation_ticks{60};
};

} // namespace bof3
