#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <numeric>
#include <span>

namespace bof3 {

// Rules for an imported record. The adapter owns the file layout and supplies
// the payload with its stored checksum field cleared.
struct SaveRecord {
    enum class Sound : u8 { Corrupt, Stereo, Mono };
    enum class Restore : u8 { Wait, SavedControls, DefaultControls };

    [[nodiscard]] static constexpr u16 checksum(std::span<const u8> payload) noexcept {
        return static_cast<u16>(std::accumulate(payload.begin(), payload.end(), u32{}));
    }

    [[nodiscard]] static constexpr Sound verify_payload(std::span<const u8> payload, u16 stored, bool mono) noexcept {
        if (checksum(payload) != stored) return Sound::Corrupt;
        return mono ? Sound::Mono : Sound::Stereo;
    }

    // The last fade tick still waits. Start held on the restore tick affects
    // the next read, since controls are selected before the window redraw.
    [[nodiscard]] static constexpr Restore restore_controls(u32 remaining, bool reset) noexcept {
        if (remaining) return Restore::Wait;
        return reset ? Restore::DefaultControls : Restore::SavedControls;
    }

    struct Summary {
        std::span<u8> name;
        std::span<u8> portraits;
    };

    // Save names use NUL padding. Rei has an alternate portrait in all but
    // two character archives, independently of his field position.
    static constexpr void original_summary(Summary summary, u32 archive) noexcept {
        std::ranges::fill(std::ranges::find(summary.name, 0), summary.name.end(), 0);
        constexpr u8 rei = 4;
        constexpr u8 alternate = 11;
        if (archive != 5 && archive != 12) std::ranges::replace(summary.portraits, rei, alternate);
    }

    struct Slot {
        u16 checksum{};
        bool append{};
    };

    [[nodiscard]] static constexpr Slot build(std::span<const u8> payload, u32 row, u32 count) noexcept {
        return {checksum(payload), row == count};
    }

    decltype(&original_summary) summarize{original_summary};
    decltype(&verify_payload) verify{verify_payload};
    decltype(&restore_controls) restore{restore_controls};
    u32 confirmation_ticks{60};
};

} // namespace bof3
