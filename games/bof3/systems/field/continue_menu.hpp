#pragma once

#include <bof3/systems/save/save_record.hpp>
#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// A card scan supplies the endpoints. With only one readable card they coincide.
struct ContinueMenu {
    enum class Action : u8 { Wait, Accept, Back, Empty };

    enum class Status : u8 { Ready, Timeout, Inserted, Error, Full, Loaded, NoFile, BadChecksum, NoCard, Unknown };
    enum class Notice : u8 { Missing, Inserted, Error, Full, Loaded, NoFile, BadChecksum, Failed };
    enum class Route : u8 { Retry, Title, Restore };
    struct Report {
        Notice notice{};
        Route route{Route::Retry};
    };
    struct Ports {
        bool first, second;
    };

    Ports (*scan)(Status, Status) noexcept = [](Status first, Status second) noexcept {
        const auto available = [](Status value) { return value == Status::Ready || value == Status::Inserted; };
        return Ports{available(first), available(second)};
    };

    Report (*report)(Status) noexcept = [](Status status) noexcept -> Report {
        switch (status) {
        case Status::Timeout:
            return {Notice::Missing};
        case Status::Inserted:
            return {Notice::Inserted};
        case Status::Error:
            return {Notice::Error};
        case Status::Full:
            return {Notice::Full};
        case Status::Loaded:
            return {Notice::Loaded, Route::Restore};
        case Status::NoFile:
            return {Notice::NoFile};
        case Status::BadChecksum:
            return {Notice::BadChecksum};
        case Status::NoCard:
            return {Notice::Missing, Route::Title};
        default:
            return {Notice::Failed};
        }
    };

    // Confirm takes priority over automatic dismissal and preserves the timer.
    enum class Response : u8 { Wait, Acknowledge, Advance, CountDown, Expire };
    [[nodiscard]] static constexpr Response Respond(bool confirm, bool loaded, u32 remaining) noexcept {
        if (confirm) return loaded ? Response::Advance : Response::Acknowledge;
        if (!loaded) return Response::Wait;
        return remaining == 1 ? Response::Expire : Response::CountDown;
    }

    u32 (*card)(u32 current, u32 first, u32 second, bool move) noexcept = [](u32 current, u32 first, u32 second,
                                                                             bool move) noexcept {
        if (!move) return current;
        return current == first ? second : first;
    };

    u32 (*slot)(u32 current, u32 count, bool up, bool down) noexcept = [](u32 current, u32 count, bool up,
                                                                          bool down) noexcept {
        if (!count || current >= count) return 0u;
        if (up) return current == 0 ? count - 1 : current - 1;
        if (!down) return current;
        return current + 1 == count ? 0u : current + 1;
    };

    // An empty slot consumes confirmation even if Cancel is also held.
    Action (*choose)(bool confirm, bool cancel, bool occupied) noexcept = [](bool confirm, bool cancel,
                                                                             bool occupied) noexcept {
        if (confirm) return occupied ? Action::Accept : Action::Empty;
        return cancel ? Action::Back : Action::Wait;
    };

    SaveRecord record{};

    [[nodiscard]] bool Valid() const noexcept {
        return scan && report && card && slot && choose && record.summarize && record.verify && record.restore;
    }
};

} // namespace bof3
