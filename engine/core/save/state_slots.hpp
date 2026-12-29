#pragma once

// Portable state-slot envelope codec (10 user slots + suspend + auto-backup),
// safe-boundary dispatch queue, integrity policy, and diagnostic credential redaction.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace io {

using core::byte;
using core::ByteSpan;
using core::Expected;
using core::f64;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr u32 kStateSlotSchemaVersion = 1u;
inline constexpr std::array<byte, 4> kStateSlotMagic = {byte{'O'}, byte{'B'}, byte{'S'}, byte{'T'}};
inline constexpr u64 kDefaultMaxStateSlotBytes = std::numeric_limits<u64>::max();
inline constexpr u32 kStateSlotCount = 10u;
inline constexpr u32 kSuspendSlotIndex = 100u;
inline constexpr u32 kAutoBackupSlotIndex = 101u;
inline constexpr u32 kStateThumbWidth = 160u;
inline constexpr u32 kStateThumbHeight = 120u;
inline constexpr f64 kSafeSaveTimeoutSec = 8.0;
inline constexpr f64 kSafeLoadTimeoutSec = 60.0;

enum class StateSlotError : u8 {
    InvalidMagic,
    UnsupportedSchema,
    UnsupportedLegacySnapshot,
    Truncated,
    ChecksumMismatch,
    DiscMismatch,
    ToggleMismatch,
    SizeLimitExceeded,
};

struct StateSlotEnvelope {
    u32 schema_version = kStateSlotSchemaVersion;
    u32 slot_index = 0u;
    core::Str disc_sha256{};
    u64 toggle_digest = 0u;
    std::vector<core::Str> enabled_mod_ids{};
    u64 timestamp_utc = 0u;
    u32 thumb_w = 0u;
    u32 thumb_h = 0u;
    std::vector<byte> thumb_rgb{};
    std::vector<byte> payload{};
};

[[nodiscard]] Expected<std::vector<byte>, StateSlotError> EncodeStateSlotEnvelope(const StateSlotEnvelope& env);

[[nodiscard]] Expected<StateSlotEnvelope, StateSlotError>
DecodeStateSlotEnvelope(ByteSpan data, core::StrView expected_disc_sha256 = {}, u64 expected_toggle_digest = 0u,
                        core::Span<const core::StrView> rejected_legacy_magics = {});

enum class PendingBoundaryOp : u8 {
    None = 0,
    Save,
    Load,
};

class SafeBoundaryQueue {
public:
    void EnqueueSave(u32 slot) noexcept;
    void EnqueueLoad(u32 slot) noexcept;

    [[nodiscard]] core::Opt<std::pair<PendingBoundaryOp, u32>> Step(f64 dt_sec, bool at_safe_boundary) noexcept;

    [[nodiscard]] bool HasPending() const noexcept { return m_op != PendingBoundaryOp::None; }
    [[nodiscard]] bool TimedOut() const noexcept { return m_timed_out; }
    void Cancel() noexcept;

private:
    PendingBoundaryOp m_op = PendingBoundaryOp::None;
    u32 m_slot = 0u;
    f64 m_elapsed_sec = 0.0;
    bool m_timed_out = false;
};

[[nodiscard]] core::Opt<u32> SelectStartupRestoreSlot(core::Opt<u32> explicit_slot, bool has_suspend) noexcept;

struct IntegrityPolicy {
    bool vanilla_locked = false;
    bool hardcore_locked = false;

    [[nodiscard]] constexpr bool IsRestricted() const noexcept { return vanilla_locked || hardcore_locked; }
    [[nodiscard]] constexpr bool AllowsMods() const noexcept { return !IsRestricted(); }
    [[nodiscard]] constexpr bool AllowsAssists() const noexcept { return !IsRestricted(); }
    [[nodiscard]] constexpr bool AllowsRewind() const noexcept { return !IsRestricted(); }
    [[nodiscard]] constexpr bool AllowsStateSlots() const noexcept { return !IsRestricted(); }
    [[nodiscard]] constexpr bool AllowsFastForward() const noexcept { return !IsRestricted(); }
    [[nodiscard]] constexpr bool AllowsDevMode() const noexcept { return !IsRestricted(); }
};

[[nodiscard]] core::Str RedactCredentialForDiagnostics(core::StrView text);

} // namespace io
