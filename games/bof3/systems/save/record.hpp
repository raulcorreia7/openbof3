#pragma once

#include <bof3/assets/schema/types.hpp>

#include <algorithm>
#include <numeric>
#include <span>

namespace bof3 {

// Rules for an imported record. The adapter owns the file layout and supplies
// the payload with its stored checksum field cleared.
struct SaveRecord {
    enum class Sound : u8 { Corrupt, Stereo, Mono };
    enum class Restore : u8 { Wait, SavedControls, DefaultControls };

    [[nodiscard]] static constexpr u16 Checksum(std::span<const u8> payload) noexcept {
        return static_cast<u16>(std::accumulate(payload.begin(), payload.end(), u32{}));
    }

    [[nodiscard]] static constexpr Sound VerifyPayload(std::span<const u8> payload, u16 stored, bool mono) noexcept {
        if (Checksum(payload) != stored) return Sound::Corrupt;
        return mono ? Sound::Mono : Sound::Stereo;
    }

    // The last fade tick still waits. Start held on the restore tick affects
    // the next read, since controls are selected before the window redraw.
    [[nodiscard]] static constexpr Restore RestoreControls(u32 remaining, bool reset) noexcept {
        if (remaining) return Restore::Wait;
        return reset ? Restore::DefaultControls : Restore::SavedControls;
    }

    struct Summary {
        std::span<u8> name;
        std::span<u8> portraits;
    };

    static constexpr u32 kArchiveKeepReiFirst = 5u;
    static constexpr u32 kArchiveKeepReiSecond = 12u;
    static constexpr u32 kDefaultConfirmationTicks = 60u;

    // Save names use NUL padding. Rei has an alternate portrait in all but
    // two character archives, independently of his field position.
    static constexpr void OriginalSummary(Summary summary, u32 archive) noexcept {
        std::ranges::fill(std::ranges::find(summary.name, 0), summary.name.end(), 0);
        constexpr u8 kRei = 4;
        constexpr u8 kAlternate = 11;
        if (archive != kArchiveKeepReiFirst && archive != kArchiveKeepReiSecond)
            std::ranges::replace(summary.portraits, kRei, kAlternate);
    }

    struct Slot {
        u16 checksum{};
        bool append{};
    };

    [[nodiscard]] static constexpr Slot Build(std::span<const u8> payload, u32 row, u32 count) noexcept {
        return {Checksum(payload), row == count};
    }

    decltype(&OriginalSummary) summarize{OriginalSummary};
    decltype(&VerifyPayload) verify{VerifyPayload};
    decltype(&RestoreControls) restore{RestoreControls};
    u32 confirmation_ticks{kDefaultConfirmationTicks};
};

} // namespace bof3
