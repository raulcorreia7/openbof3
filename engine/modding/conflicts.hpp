#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace modding {

// Only Missing falls through to lower layers or host content.
enum class LookupStatus : core::u8 {
    Found = 0,
    Missing,
    Masked,
    Invalid,
    Unsupported,
};

[[nodiscard]] constexpr core::StrView LookupStatusName(LookupStatus status) noexcept {
    switch (status) {
    case LookupStatus::Found:
        return "found";
    case LookupStatus::Missing:
        return "missing";
    case LookupStatus::Masked:
        return "masked";
    case LookupStatus::Invalid:
        return "invalid";
    case LookupStatus::Unsupported:
        return "unsupported";
    }
    return "unknown";
}

struct OverriddenClaim {
    core::Str pack_id{};
    core::i32 priority = 0;
    bool masked = false;

    [[nodiscard]] bool operator==(const OverriddenClaim&) const noexcept = default;
};

struct ConflictDiagnostic {
    core::Str key{};
    core::Str winning_pack_id{};
    core::i32 winning_priority = 0;
    LookupStatus winning_status = LookupStatus::Found;
    std::vector<OverriddenClaim> overridden{};

    [[nodiscard]] bool operator==(const ConflictDiagnostic&) const noexcept = default;
};

} // namespace modding
