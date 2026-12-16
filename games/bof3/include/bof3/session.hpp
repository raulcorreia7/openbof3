#pragma once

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

struct SessionPad {
    bool up{}, down{}, left{}, right{};
    bool confirm{}, cancel{}, menu{}, select{}, west{}, north{};
    bool previous{}, next{}, action{}, leader{};
};

struct Session {
    static constexpr std::uint64_t schema = 0x424f463353455301ULL;
    static constexpr std::uint32_t version = 1;
    std::uint32_t abi_version{version};
    std::uint32_t struct_size{sizeof(Session)};
    void* instance{};
    bool (*tick)(void*, const SessionPad*, SessionFrame*) noexcept {};
    void (*destroy)(void*) noexcept {};

    [[nodiscard]] bool valid() const noexcept {
        return abi_version == version && struct_size >= sizeof(Session) && instance && tick && destroy;
    }
};
} // namespace bof3

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept;
