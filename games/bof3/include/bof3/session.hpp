#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace foundation::io {
class vfs;
}

namespace bof3 {

struct SessionControls;
struct SessionDisc;

// Borrowed telemetry and stereo samples remain valid until the next tick.
struct SessionFrame {
    std::uint64_t ticks{};
    const char* last_image{};
    const std::int16_t* samples{};
    std::uint32_t sample_count{};
    std::uint32_t stub_count{};
};

// Source pixels are native RGBA words. A hit fills a fourfold image on both axes.
struct SessionTextures {
    void* context{};
    bool (*resolve)(void*, std::uint32_t width, std::uint32_t height, const std::uint32_t* native,
                    std::uint32_t* output) noexcept {};
    bool (*contains)(void*, std::uint32_t width, std::uint32_t height) noexcept {};
    // Zero disables cross-tick reuse. Increment on each successful pack change.
    std::uint64_t generation{};
    // Keep replacement samples in a separate display surface. Readbacks stay native.
    bool high_resolution{};
};

struct SessionPad {
    // The provider may borrow these bindings only during this call to tick.
    const SessionControls* controls{};
    SessionTextures textures{};
    bool up{}, down{}, left{}, right{};
    bool confirm{}, cancel{}, menu{}, select{}, west{}, north{};
    bool previous{}, next{}, action{}, leader{}, l3{}, r3{};
};

struct Session {
    static constexpr std::uint64_t schema = 0x424f463353455301ULL;
    static constexpr std::uint32_t version = 36;
    // The target loans width * height RGBA pixels for this call only. A null result declines the frame.
    using AcquireDisplay = std::uint8_t* (*)(void*, std::uint32_t width, std::uint32_t height, float aspect) noexcept;
    enum class OpenError : std::uint32_t { Incompatible, Media, Verification, Startup, None };
    std::uint32_t abi_version{version};
    std::uint32_t struct_size{sizeof(Session)};
    std::uint32_t sample_rate{};
    double tick_rate{};
    void* instance{};
    bool (*bind_profile)(void*, const char*) noexcept {};
    bool (*tick)(void*, const SessionPad*, SessionFrame*) noexcept {};
    // Extract the latest pending display without advancing input, audio or simulation.
    bool (*present)(void*, void*, AcquireDisplay) noexcept {};
    void (*destroy)(void*) noexcept {};
    // A provider that rejects the ABI must leave the caller's storage untouched.
    OpenError open_error{OpenError::Incompatible};
    // Providers describe their slot layout. Independent games size their own worlds.
    std::uint32_t turn_slots{};
    // The provider owns the source. Only the content adapter can interpret and publish a mod layer.
    const SessionDisc* disc{};
    bool (*load_media)(const SessionDisc&, const foundation::io::vfs&, std::string&) noexcept {};

    [[nodiscard]] bool valid() const noexcept {
        return abi_version == version && struct_size >= sizeof(Session) && sample_rate && tick_rate > 0 && instance &&
               bind_profile && tick && present && destroy;
    }
};
} // namespace bof3

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept;
