#pragma once

#include <bof3/types.hpp>

#include <string>

namespace io {
class Vfs;
}

namespace bof3 {

struct SessionControls;
struct SessionDisc;

// Borrowed telemetry and stereo samples remain valid until the next tick.
struct SessionFrame {
    u64 ticks{};
    const char* last_image{};
    const i16* samples{};
    u32 sample_count{};
    u32 stub_count{};
};

// Borrowed until the next bind or unbind. Resolve returns a fourfold RGBA image.
// Change generation whenever a context's contents or resolver change, including
// when reusing a context address. Zero disables reuse between binds.
struct SessionTextures {
    void* context{};
    bool (*resolve)(void*, u32 width, u32 height, const u32* native, u32* output) noexcept {};
    bool (*contains)(void*, u32 width, u32 height) noexcept {};
    u64 generation{};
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
    static constexpr u64 kSchema = 0x424f463353455301ULL;
    static constexpr u32 kVersion = 39;
    // The target loans width * height RGBA pixels for this call only. A null result declines the frame.
    using AcquireDisplay = u8* (*)(void*, u32 width, u32 height, f32 aspect) noexcept;
    enum class OpenError : u8 { Incompatible, Media, Verification, Startup, None };
    u32 abi_version{kVersion};
    u32 struct_size{sizeof(Session)};
    u32 sample_rate{};
    f64 tick_rate{};
    void* instance{};
    bool (*bind_profile)(void*, const char*) noexcept {};
    bool (*tick)(void*, const SessionPad*, SessionFrame*) noexcept {};
    // Extract the latest pending display without advancing input, audio or simulation.
    bool (*present)(void*, void*, AcquireDisplay) noexcept {};
    void (*destroy)(void*) noexcept {};
    // A provider that rejects the ABI must leave the caller's storage untouched.
    OpenError open_error{OpenError::Incompatible};
    // Providers describe their slot layout. Independent games size their own worlds.
    u32 turn_slots{};
    u32 script_slots{};
    // The provider owns the source. Only the content adapter can interpret and publish a mod layer.
    const SessionDisc* disc{};
    bool (*load_media)(const SessionDisc&, const io::Vfs&, std::string&) noexcept {};

    [[nodiscard]] bool Valid() const noexcept {
        return abi_version == kVersion && struct_size >= sizeof(Session) && sample_rate && tick_rate > 0 && instance &&
               bind_profile && tick && present && destroy;
    }
};
} // namespace bof3

extern "C" bool bof3_open_session(const char* path, bof3::Session* session) noexcept;
