#pragma once

// Binary handover snapshot codec for the native bof3-decomp runtime.
// Encodes and validates the build fingerprint, PS1 guest RAM, scratchpad,
// arenas, primitive arena, overlay image roster, ASLR-safe resident state
// pointers, audited coroutine resume sites, kernel/GPU/CD/XA/SPU/MemCard
// chunks, and host-side ExtendedState sidecar.

#include <engine/core/scalars.hpp>

#include <functional>
#include <span>
#include <vector>

namespace bof3::bridge {

class OverlayRegistry;

using ::core::byte;
using ::core::u32;
using ::core::u64;
using ::core::u8;

struct VideoCaptureHooks {
    void* user_data = nullptr;
    bool (*capture_vram_gpu)(void* user_data, std::vector<u8>& out_vram, std::vector<u8>& out_gpu) = nullptr;
    void (*capture_scene)(void* user_data, std::vector<u8>& out_scene) = nullptr;
    bool (*restore_vram_gpu)(void* user_data, std::span<const u8> vram, std::span<const u8> gpu) = nullptr;
    std::function<void()> (*stage_scene)(void* user_data, std::span<const u8> scene) = nullptr;
};

struct ModuleSaveState {
    bool booted = false;
    bool vanilla = false;
    u64 tick_count = 0u;
    std::span<const u8> scratchpad{};
    const OverlayRegistry* overlays = nullptr;
    VideoCaptureHooks video{};
    bool external_cards = false;
};

struct ModuleLoadTarget {
    bool* booted = nullptr;
    bool* skip_logo_movie = nullptr;
    std::span<u8> scratchpad{};
    OverlayRegistry* overlays = nullptr;
    VideoCaptureHooks video{};
    u64* out_tick_count = nullptr;
    bool* out_vanilla = nullptr;
    bool external_cards = false;
};

[[nodiscard]] u64 ComputeModuleBuildFingerprint();
[[nodiscard]] bool SaveDecompSnapshot(const ModuleSaveState& input, std::vector<byte>& out_bytes);
[[nodiscard]] bool LoadDecompSnapshot(std::span<const byte> bytes, const ModuleLoadTarget& ctx);

} // namespace bof3::bridge
