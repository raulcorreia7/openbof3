#include <bof3/continue_menu.hpp>

#include "session_menu.h"

#include <array>

unsigned session_load_card(unsigned current, unsigned first, unsigned second, int move) {
    return session_continue().card(current, first, second, move != 0);
}

unsigned session_load_slot(unsigned current, unsigned count, int up, int down) {
    return session_continue().slot(current, count, up != 0, down != 0);
}

LoadAction session_load_action(int confirm, int cancel, int occupied) {
    using Action = bof3::ContinueMenu::Action;
    static_assert(static_cast<int>(Action::Wait) == LOAD_WAIT && static_cast<int>(Action::Accept) == LOAD_ACCEPT &&
                  static_cast<int>(Action::Back) == LOAD_BACK && static_cast<int>(Action::Empty) == LOAD_EMPTY);
    return static_cast<LoadAction>(session_continue().choose(confirm != 0, cancel != 0, occupied != 0));
}

namespace {
using Menu = bof3::ContinueMenu;

Menu::Status card_status(int code) {
    if (code < 0 || code > static_cast<int>(Menu::Status::NoCard)) return Menu::Status::Unknown;
    return static_cast<Menu::Status>(code);
}
} // namespace

unsigned session_load_ports(int first, int second) {
    const auto ports = session_continue().scan(card_status(first), card_status(second));
    return (ports.first ? 1u : 0u) | (ports.second ? 2u : 0u);
}

LoadReport session_load_report(int status) {
    const auto report = session_continue().report(card_status(status));
    // Text offsets are relative to the START message bank. Step 2 retries the scan.
    constexpr std::array<unsigned char, 8> messages{12, 13, 14, 15, 11, 17, 18, 16};
    const auto index = static_cast<std::size_t>(report.notice);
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

LoadResponse session_load_response(int confirm, int loaded, unsigned remaining) {
    using Response = Menu::Response;
    static_assert(
        static_cast<int>(Response::Wait) == LOAD_HOLD && static_cast<int>(Response::Acknowledge) == LOAD_ACKNOWLEDGE &&
        static_cast<int>(Response::Advance) == LOAD_ADVANCE &&
        static_cast<int>(Response::CountDown) == LOAD_COUNTDOWN && static_cast<int>(Response::Expire) == LOAD_EXPIRE);
    return static_cast<LoadResponse>(Menu::respond(confirm != 0, loaded != 0, remaining));
}

LoadVerification session_load_verify(const unsigned char* payload, unsigned length, unsigned short stored, int mono) {
    const auto& policy = session_continue().record;
    using Sound = bof3::SaveRecord::Sound;
    static_assert(static_cast<int>(Sound::Corrupt) == LOAD_CORRUPT && static_cast<int>(Sound::Stereo) == LOAD_STEREO &&
                  static_cast<int>(Sound::Mono) == LOAD_MONO);
    const auto sound = policy.verify({payload, length}, stored, mono != 0);
    return {static_cast<LoadSound>(sound), policy.confirmation_ticks};
}

LoadRestore session_load_restore(unsigned remaining, int reset) {
    using Restore = bof3::SaveRecord::Restore;
    static_assert(static_cast<int>(Restore::Wait) == LOAD_FADE &&
                  static_cast<int>(Restore::SavedControls) == LOAD_SAVED &&
                  static_cast<int>(Restore::DefaultControls) == LOAD_DEFAULTS);
    return static_cast<LoadRestore>(session_continue().record.restore(remaining, reset != 0));
}

void session_record_summary(unsigned char* name, unsigned length, unsigned char* portraits, unsigned count,
                            unsigned archive) {
    session_continue().record.summarize({{name, length}, {portraits, count}}, archive);
}

RecordSlot session_record_build(const unsigned char* payload, unsigned length, unsigned row, unsigned count) {
    const auto slot = bof3::SaveRecord::build({payload, length}, row, count);
    return {slot.checksum, slot.append};
}
