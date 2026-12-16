#pragma once

#include <cstdint>
#include <numeric>
#include <span>

namespace bof3 {

// Rules for an imported record. The adapter owns the file layout and supplies
// the payload with its stored checksum field cleared.
struct SaveRecord {
    enum class Sound { Corrupt, Stereo, Mono };
    enum class Restore { Wait, SavedControls, DefaultControls };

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

    decltype(&verify_payload) verify{verify_payload};
    decltype(&restore_controls) restore{restore_controls};
    unsigned confirmation_ticks{60};
};

} // namespace bof3
