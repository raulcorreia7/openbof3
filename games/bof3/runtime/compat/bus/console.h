#pragma once

#include <engine/core/scalars.hpp>

#include "compat/bus/arena.h"
#include "compat/cdrom/cd.h"
#include "compat/cdrom/movie.h"
#include "compat/cdrom/xa_decoder.h"
#include "compat/kernel/vsync.h"
#include "compat/memcard/memcard.h"
#include "compat/spu/spu.h"

namespace psx {

struct Console {
    Console();

    void Init();
    void SoftReset();
    void Shutdown();

    SPU spu{};
    XaDecoder xa{};
    CdDrive cd{};
    MoviePlayback movie{};
    MemoryCards memcards{};
    EventKernel events{};
    MemoryArenas arenas{};
};

[[nodiscard]] bool HasActiveConsole() noexcept;
[[nodiscard]] Console* ActiveConsole();
Console* SetActiveConsole(Console* console) noexcept;

// Narrow host-side memory accessors so runtime/platform layers never include
// internal bus headers (address_space.h / arena.h) directly.
[[nodiscard]] std::span<const u8> ActiveArenaRamSpan() noexcept;
[[nodiscard]] bool CanonicalizeActiveScratchpad(std::span<u8> out) noexcept;
[[nodiscard]] u8* ResolveGuestByte(u32 address) noexcept;
[[nodiscard]] u32 TryPackGuestAddress(const void* host) noexcept;
[[nodiscard]] bool IsValidConsoleGuestAddress(u32 address) noexcept;
[[nodiscard]] bool FitsConsoleSnapshotRegion(u32 address, u64 size) noexcept;
[[nodiscard]] std::span<const u8> ConsoleLowGuestRam() noexcept;
[[nodiscard]] bool RestoreConsoleLowGuestRam(std::span<const u8> bytes) noexcept;
void ResetConsoleGuestRam() noexcept;
void SeedConsoleKernelRam();
void SetConsoleStaticImageAnchor(const void* anchor) noexcept;
[[nodiscard]] bool ConsoleHasGPUTagHostFallback() noexcept;
void ClearConsoleGPUTagHostFallback() noexcept;

} // namespace psx
