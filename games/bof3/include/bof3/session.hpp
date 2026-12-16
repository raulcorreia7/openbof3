#pragma once

#include <bof3/title_sequence.hpp>

#include <cstdint>

namespace bof3 {

// Borrowed output remains valid until the next tick. A null image repeats the last display.
struct SessionFrame {
    std::uint64_t ticks{};
    const char* last_image{};
    const std::uint8_t* rgba{};
    std::uint32_t width{}, height{};
    float aspect{};
    const std::int16_t* samples{};
    std::uint32_t sample_count{};
    std::uint32_t stub_count{};
};

// Borrowed only for one tick. Menus request repeats at their own cadence.
struct SessionControls {
    void* world{};
    std::uint32_t (*repeat)(void*, std::uint32_t held, std::uint32_t pressed) noexcept {};
    void (*reset)(void*, bool clear_delay) noexcept {};
    TitleSequence* title{};
    TitleSequence::Action (*advance_title)(TitleSequence&, const TitleSequence::Input&) noexcept =
        [](TitleSequence& sequence, const TitleSequence::Input& input) noexcept { return sequence.advance(input); };
};

struct SessionPad {
    SessionControls controls{};
    bool up{}, down{}, left{}, right{};
    bool confirm{}, cancel{}, menu{}, select{}, west{}, north{};
    bool previous{}, next{}, action{}, leader{}, l3{}, r3{};
};

struct Session {
    static constexpr std::uint64_t schema = 0x424f463353455301ULL;
    static constexpr std::uint32_t version = 5;
    std::uint32_t abi_version{version};
    std::uint32_t struct_size{sizeof(Session)};
    std::uint32_t sample_rate{};
    double tick_rate{};
    void* instance{};
    bool (*bind_profile)(void*, const char*) noexcept {};
    bool (*tick)(void*, const SessionPad*, SessionFrame*) noexcept {};
    void (*destroy)(void*) noexcept {};

    [[nodiscard]] bool valid() const noexcept {
        return abi_version == version && struct_size >= sizeof(Session) && sample_rate && tick_rate > 0 && instance &&
               bind_profile && tick && destroy;
    }
};
} // namespace bof3

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept;
