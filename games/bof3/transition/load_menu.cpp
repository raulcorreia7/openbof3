#include <bof3/continue_menu.hpp>
#include <bof3/types.hpp>

#include "session_menu.h"

#include <array>

using bof3::usize;

bof3::u32 session_load_card(bof3::u32 current, bof3::u32 first, bof3::u32 second, bof3::i32 move) {
    return session_continue().card(current, first, second, move != 0);
}

bof3::u32 session_load_slot(bof3::u32 current, bof3::u32 count, bof3::i32 up, bof3::i32 down) {
    return session_continue().slot(current, count, up != 0, down != 0);
}

LoadAction session_load_action(bof3::i32 confirm, bof3::i32 cancel, bof3::i32 occupied) {
    using Action = bof3::ContinueMenu::Action;
    static_assert(
        static_cast<bof3::i32>(Action::Wait) == LOAD_WAIT && static_cast<bof3::i32>(Action::Accept) == LOAD_ACCEPT &&
        static_cast<bof3::i32>(Action::Back) == LOAD_BACK && static_cast<bof3::i32>(Action::Empty) == LOAD_EMPTY);
    return static_cast<LoadAction>(session_continue().choose(confirm != 0, cancel != 0, occupied != 0));
}

namespace {
using Menu = bof3::ContinueMenu;

Menu::Status card_status(bof3::i32 code) {
    if (code < 0 || code > static_cast<bof3::i32>(Menu::Status::NoCard)) return Menu::Status::Unknown;
    return static_cast<Menu::Status>(code);
}
} // namespace

bof3::u32 session_load_ports(bof3::i32 first, bof3::i32 second) {
    const auto ports = session_continue().scan(card_status(first), card_status(second));
    return (ports.first ? 1u : 0u) | (ports.second ? 2u : 0u);
}

LoadReport session_load_report(bof3::i32 status) {
    const auto report = session_continue().report(card_status(status));
    // Text offsets are relative to the START message bank. Step 2 retries the scan.
    constexpr std::array<bof3::u8, 8> messages{12, 13, 14, 15, 11, 17, 18, 16};
    const auto index = static_cast<usize>(report.notice);
    const auto message = index < messages.size() ? messages[index] : messages.back();
    switch (report.route) {
    case Menu::Route::Title:
        return {message, 0, 1};
    case Menu::Route::Restore:
        return {message, 15, 3};
    default:
        return {message, 2, 3};
    }
}

LoadResponse session_load_response(bof3::i32 confirm, bof3::i32 loaded, bof3::u32 remaining) {
    using Response = Menu::Response;
    static_assert(static_cast<bof3::i32>(Response::Wait) == LOAD_HOLD &&
                  static_cast<bof3::i32>(Response::Acknowledge) == LOAD_ACKNOWLEDGE &&
                  static_cast<bof3::i32>(Response::Advance) == LOAD_ADVANCE &&
                  static_cast<bof3::i32>(Response::CountDown) == LOAD_COUNTDOWN &&
                  static_cast<bof3::i32>(Response::Expire) == LOAD_EXPIRE);
    return static_cast<LoadResponse>(Menu::respond(confirm != 0, loaded != 0, remaining));
}

LoadVerification session_load_verify(const bof3::u8* payload, bof3::u32 length, bof3::u16 stored, bof3::i32 mono) {
    const auto& policy = session_continue().record;
    using Sound = bof3::SaveRecord::Sound;
    static_assert(static_cast<bof3::i32>(Sound::Corrupt) == LOAD_CORRUPT &&
                  static_cast<bof3::i32>(Sound::Stereo) == LOAD_STEREO &&
                  static_cast<bof3::i32>(Sound::Mono) == LOAD_MONO);
    const auto sound = policy.verify({payload, length}, stored, mono != 0);
    return {static_cast<LoadSound>(sound), policy.confirmation_ticks};
}

LoadRestore session_load_restore(bof3::u32 remaining, bof3::i32 reset) {
    using Restore = bof3::SaveRecord::Restore;
    static_assert(static_cast<bof3::i32>(Restore::Wait) == LOAD_FADE &&
                  static_cast<bof3::i32>(Restore::SavedControls) == LOAD_SAVED &&
                  static_cast<bof3::i32>(Restore::DefaultControls) == LOAD_DEFAULTS);
    return static_cast<LoadRestore>(session_continue().record.restore(remaining, reset != 0));
}

void session_record_summary(bof3::u8* name, bof3::u32 length, bof3::u8* portraits, bof3::u32 count, bof3::u32 archive) {
    session_continue().record.summarize({{name, length}, {portraits, count}}, archive);
}

RecordSlot session_record_build(const bof3::u8* payload, bof3::u32 length, bof3::u32 row, bof3::u32 count) {
    const auto slot = bof3::SaveRecord::build({payload, length}, row, count);
    return {slot.checksum, slot.append};
}
