#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstdint>
#include <optional>

namespace psx {
struct ExecHeader {
    u32 key[2];
    u32 text;
    u32 data;
    u32 pc0;
    u32 gp0;
    u32 t_addr;
    u32 t_size;
    u32 d_addr;
    u32 d_size;
    u32 b_addr;
    u32 b_size;
};

using ProgramRunner = i32 (*)(const ExecHeader& header);

void SetProgramRunner(ProgramRunner runner);

bool StartGame(void (*entry)());

void ShutdownKernel();

bool ResumeGame();

void YieldAtVSync();
void YieldOneVBlank();

[[nodiscard]] bool IsInGameFiber() noexcept;

void SetResumeSite(u8 site) noexcept;

[[nodiscard]] int ActiveThreadIndex();

using ResumeSites = std::array<u8, 8>;
inline constexpr ResumeSites kGameLoopSites{1, 7};

// A suspended main thread and every open worker must have published an audited site.
[[nodiscard]] std::optional<ResumeSites> CurrentResumeSites() noexcept;
[[nodiscard]] bool ValidResumeSites(const ResumeSites& sites) noexcept;
[[nodiscard]] bool IsGameLoopSites(const ResumeSites& sites) noexcept;
using WorkerEntry = void (*)();
[[nodiscard]] bool CanResume(const ResumeSites& saved, WorkerEntry game_loop = nullptr) noexcept;

[[nodiscard]] bool RestoreWorkers(const ResumeSites& saved, WorkerEntry game_loop);
void RetireUnsavedWorkers(const ResumeSites& saved) noexcept;

} // namespace psx
