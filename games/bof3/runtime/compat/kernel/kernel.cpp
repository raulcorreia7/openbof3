#include "compat/kernel/kernel.h"

#include "compat/bus/console.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/vsync.h"
#include "compat/psyq/kernel.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#if defined(__SANITIZE_ADDRESS__)
  #define PSX_KERNEL_ASAN 1
#elif defined(__has_feature)
  #if __has_feature(address_sanitizer)
    #define PSX_KERNEL_ASAN 1
  #endif
#endif

#if defined(PSX_KERNEL_ASAN) && defined(__linux__)
  #define PSX_KERNEL_USE_UCONTEXT 1
  #include <memory>
  #include <sanitizer/common_interface_defs.h>
  #include <ucontext.h>
  #include <vector>
#else
  #define PSX_KERNEL_USE_UCONTEXT 0
  // Pre-include Emscripten headers outside minicoro's extern "C" block.
  #if defined(__EMSCRIPTEN__)
    #include <emscripten/emscripten.h>
    #include <emscripten/fiber.h>
  #endif
  #define MINICORO_IMPL
  #define MCO_NO_MULTITHREAD
  #include <minicoro.h>
#endif

namespace {
constexpr u32 kThreadIDBase = 0xFF000000U;
constexpr i32 kInvalidThreadID = -1;
constexpr u32 kThreadIndexMask = 0xFFFFU;
constexpr int kMaxThreads = static_cast<int>(psx::ResumeSites{}.size());
constexpr u8 kMainResumeSite = 1;
constexpr u8 kFirstWorkerSite = 2;
constexpr u8 kGameLoadSite = 4;
constexpr u8 kTitleLoopSite = 5;
constexpr u8 kTitleLoadSite = 6;
constexpr u8 kLastWorkerSite = 7;
constexpr usize kStackSize = usize{128U} * 1024U;
constexpr usize kMainStackSize = usize{1024U} * 1024U;

#if PSX_KERNEL_USE_UCONTEXT
struct Fiber {
    ucontext_t ctx{};
    ucontext_t caller_ctx{};
    std::vector<std::byte> stack;
    void (*fn)(int) = nullptr;
    int index = 0;
    bool dead = false;
    void* caller_fake_stack = nullptr;
    const void* caller_stack_bottom = nullptr;
    usize caller_stack_size = 0;
};
#endif

#if !PSX_KERNEL_USE_UCONTEXT
struct McoCoroDeleter {
    void operator()(mco_coro* coro) const noexcept {
        if (coro != nullptr) {
            mco_destroy(coro);
        }
    }
};

using UniqueCoro = std::unique_ptr<mco_coro, McoCoroDeleter>;
#endif

struct KernelState {
    void (*main_fn)() = nullptr;
    std::array<psx::WorkerEntry, kMaxThreads> entry{};
#if PSX_KERNEL_USE_UCONTEXT
    std::array<std::unique_ptr<Fiber>, kMaxThreads> coro{};
    Fiber* active_fiber = nullptr;
#else
    std::array<UniqueCoro, kMaxThreads> coro{};
#endif
    std::array<bool, kMaxThreads> open{};
    psx::ResumeSites resume_sites{};
    int current = 0;
    int next = 0;
    bool at_vsync = false;
    bool runtime_initialized = false;
    psx::ProgramRunner program_runner = nullptr;
};

KernelState s_kernel;

void RunThreadBody(int index) {
    if (index == 0) {
        s_kernel.main_fn();
        return;
    }
    const auto self = static_cast<usize>(index);
    s_kernel.entry[self]();
    s_kernel.open[self] = false;
    s_kernel.resume_sites[self] = 0;
    s_kernel.next = 0;
}

#if PSX_KERNEL_USE_UCONTEXT
void FiberTrampoline(int index) {
    Fiber& fiber = *s_kernel.coro[static_cast<usize>(index)];
    __sanitizer_finish_switch_fiber(nullptr, &fiber.caller_stack_bottom, &fiber.caller_stack_size);
    fiber.fn(fiber.index);
    fiber.dead = true;
    __sanitizer_start_switch_fiber(nullptr, fiber.caller_stack_bottom, fiber.caller_stack_size);
    setcontext(&fiber.caller_ctx);
}

bool CreateFiber(int index, usize stack_size) {
    const auto slot = static_cast<usize>(index);
    auto fiber = std::make_unique<Fiber>();
    fiber->stack.resize(stack_size);
    fiber->fn = RunThreadBody;
    fiber->index = index;
    if (getcontext(&fiber->ctx) != 0) {
        return false;
    }
    fiber->ctx.uc_stack.ss_sp = fiber->stack.data();
    fiber->ctx.uc_stack.ss_size = fiber->stack.size();
    fiber->ctx.uc_link = nullptr;
    makecontext(&fiber->ctx, reinterpret_cast<void (*)()>(FiberTrampoline), 1, index);
    s_kernel.coro[slot] = std::move(fiber);
    return true;
}

void DestroyFiber(usize slot) {
    s_kernel.coro[slot].reset();
}

void ResumeActiveFiber(usize slot) {
    Fiber& fiber = *s_kernel.coro[slot];
    if (fiber.dead) {
        return;
    }
    s_kernel.active_fiber = &fiber;
    __sanitizer_start_switch_fiber(&fiber.caller_fake_stack, fiber.stack.data(), fiber.stack.size());
    swapcontext(&fiber.caller_ctx, &fiber.ctx);
    s_kernel.active_fiber = nullptr;
    __sanitizer_finish_switch_fiber(fiber.caller_fake_stack, nullptr, nullptr);
}

void YieldCurrentFiber() {
    Fiber& fiber = *s_kernel.active_fiber;
    void* fiber_fake_stack = nullptr;
    __sanitizer_start_switch_fiber(&fiber_fake_stack, fiber.caller_stack_bottom, fiber.caller_stack_size);
    swapcontext(&fiber.ctx, &fiber.caller_ctx);
    __sanitizer_finish_switch_fiber(fiber_fake_stack, &fiber.caller_stack_bottom, &fiber.caller_stack_size);
}

bool IsMainFiberDead() {
    return s_kernel.coro[0] == nullptr || s_kernel.coro[0]->dead;
}
#else
void MinicoroEntry(mco_coro* co) {
    const auto index = static_cast<int>(reinterpret_cast<iptr>(mco_get_user_data(co)));
    RunThreadBody(index);
}

bool CreateFiber(int index, usize stack_size) {
    const auto slot = static_cast<usize>(index);
    s_kernel.coro[slot].reset();
    mco_desc desc = mco_desc_init(MinicoroEntry, stack_size);
    desc.user_data = reinterpret_cast<void*>(static_cast<iptr>(index));
    mco_coro* raw = nullptr;
    if (mco_create(&raw, &desc) != MCO_SUCCESS) {
        return false;
    }
    s_kernel.coro[slot].reset(raw);
    return true;
}

void DestroyFiber(usize slot) {
    s_kernel.coro[slot].reset();
}

void ResumeActiveFiber(usize slot) {
    mco_resume(s_kernel.coro[slot].get());
}

void YieldCurrentFiber() {
    mco_yield(mco_running());
}

bool IsMainFiberDead() {
    return mco_status(s_kernel.coro[0].get()) == MCO_DEAD;
}
#endif

void SwitchTo(int index) {
    if (index == s_kernel.current) {
        return;
    }
    s_kernel.next = index;
    YieldCurrentFiber();
}

} // namespace

namespace psx {
void SetProgramRunner(ProgramRunner runner) {
    s_kernel.program_runner = runner;
}

bool StartGame(void (*entry)()) {
    ShutdownKernel();
    s_kernel.main_fn = entry;
    return CreateFiber(0, kMainStackSize);
}

void ShutdownKernel() {
    for (usize i = 0; i < s_kernel.coro.size(); ++i) {
        DestroyFiber(i);
        s_kernel.open[i] = false;
        s_kernel.entry[i] = nullptr;
    }
#if PSX_KERNEL_USE_UCONTEXT
    s_kernel.active_fiber = nullptr;
#endif
    s_kernel.resume_sites.fill(0);
    s_kernel.runtime_initialized = false;
    s_kernel.current = 0;
    s_kernel.next = 0;
    s_kernel.at_vsync = false;
    if (HasActiveConsole()) ActiveConsole()->movie.Reset();
}

bool ResumeGame() {
    for (;;) {
        s_kernel.at_vsync = false;
        s_kernel.next = s_kernel.current;
        const auto slot = static_cast<usize>(s_kernel.current);
        s_kernel.resume_sites[slot] = 0;
        ResumeActiveFiber(slot);
        if (IsMainFiberDead()) {
            return false;
        }
        if (s_kernel.at_vsync) {
            return true;
        }
        s_kernel.current = s_kernel.next;
    }
}

void YieldAtVSync() {
    s_kernel.at_vsync = true;
    YieldCurrentFiber();
}

void YieldOneVBlank() {
    EventKernel& events = ActiveConsole()->events;
    events.SetPendingVBlanks(1);
    events.SetLastYieldMode(0);
    YieldAtVSync();
}

bool IsInGameFiber() noexcept {
#if PSX_KERNEL_USE_UCONTEXT
    return s_kernel.active_fiber != nullptr;
#else
    return mco_running() != nullptr;
#endif
}

int ActiveThreadIndex() {
    return s_kernel.current;
}

bool ValidResumeSites(const ResumeSites& sites) noexcept {
    if (sites[0] != kMainResumeSite) {
        return false;
    }
    for (usize i = 1; i < sites.size(); ++i) {
        if (sites[i] != 0 && (sites[i] < kFirstWorkerSite || sites[i] > kLastWorkerSite)) {
            return false;
        }
    }
    return true;
}

// Game_UpdateMain publishes this site after the mode handler has returned.
// The next dispatch uses only restored globals. Nested waits have no such guarantee.
static_assert(kGameLoopSites[0] == kMainResumeSite && kGameLoopSites[1] == kLastWorkerSite);

constexpr int kNoWorkerSlot = -1;

int FindSoloWorkerSite(const ResumeSites& sites, u8 target_site) noexcept {
    if (sites[0] != kMainResumeSite) {
        return kNoWorkerSlot;
    }
    int found = kNoWorkerSlot;
    for (usize i = 1; i < sites.size(); ++i) {
        if (sites[i] == 0) {
            continue;
        }
        if (sites[i] != target_site || found != kNoWorkerSlot) {
            return kNoWorkerSlot;
        }
        found = static_cast<int>(i);
    }
    return found;
}

bool IsGameLoopSites(const ResumeSites& sites) noexcept {
    return FindSoloWorkerSite(sites, kLastWorkerSite) > 0;
}

bool CanResume(const ResumeSites& saved, WorkerEntry game_loop) noexcept {
    // A saved worker needs either its suspended caller or an audited continuation.
    if (!s_kernel.at_vsync || s_kernel.current != 0) {
        return false;
    }
    if (game_loop && IsGameLoopSites(saved) && s_kernel.runtime_initialized &&
        s_kernel.resume_sites[0] == kMainResumeSite) {
        return true;
    }
    for (usize i = 0; i < saved.size(); ++i) {
        if (saved[i] != 0 && s_kernel.resume_sites[i] != saved[i]) {
            return false;
        }
    }
    return true;
}

bool RestoreWorkers(const ResumeSites& saved, WorkerEntry game_loop) {
    if (!CanResume(saved, game_loop)) {
        return false;
    }
    if (const int target = FindSoloWorkerSite(saved, kLastWorkerSite);
        target > 0 && game_loop != nullptr && s_kernel.resume_sites[static_cast<usize>(target)] != kLastWorkerSite) {
        const auto slot = static_cast<usize>(target);
        if (!CreateFiber(target, kStackSize)) {
            return false;
        }
        s_kernel.entry[slot] = game_loop;
        s_kernel.open[slot] = true;
        s_kernel.resume_sites[slot] = kLastWorkerSite;
    }
    RetireUnsavedWorkers(saved);
    return true;
}

void RetireUnsavedWorkers(const ResumeSites& saved) noexcept {
    for (usize i = 1; i < saved.size(); ++i) {
        if (saved[i] == 0 && s_kernel.open[i]) {
            s_kernel.open[i] = false;
            s_kernel.entry[i] = nullptr;
            s_kernel.resume_sites[i] = 0;
            DestroyFiber(i);
        }
    }
}

std::optional<ResumeSites> CurrentResumeSites() noexcept {
    const auto& sites = s_kernel.resume_sites;
    if (!s_kernel.at_vsync || !ValidResumeSites(sites)) {
        return std::nullopt;
    }
    for (usize i = 1; i < sites.size(); ++i) {
        if (s_kernel.open[i] != (sites[i] != 0)) {
            return std::nullopt;
        }
    }
    return sites;
}

void SetResumeSite(u8 site) noexcept {
    const auto slot = static_cast<usize>(s_kernel.current);
    if (IsInGameFiber() && (slot == 0 || s_kernel.open[slot])) {
        s_kernel.resume_sites[slot] = site;
        // Allow boot to finish SND_Start and install SDK callbacks before replacing any worker.
        if (slot != 0 &&
            (site == kGameLoadSite || site == kTitleLoopSite || site == kTitleLoadSite || site == kLastWorkerSite)) {
            s_kernel.runtime_initialized = true;
        }
    }
}

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
i32 OpenTh(i32 (*func)(), [[maybe_unused]] u32 sp, [[maybe_unused]] u32 gp) {
    for (int i = 1; i < kMaxThreads; ++i) {
        const auto slot = static_cast<usize>(i);
        if (s_kernel.open[slot] || i == s_kernel.current) {
            continue;
        }
        s_kernel.resume_sites[slot] = 0;
        // SYS_ThreadRun casts void callbacks to the PsyQ OpenTh signature. Restore their actual type for WASM.
        s_kernel.entry[slot] = reinterpret_cast<psx::WorkerEntry>(func);
        if (!CreateFiber(i, kStackSize)) {
            break;
        }
        s_kernel.open[slot] = true;
        return static_cast<i32>(kThreadIDBase | static_cast<u32>(i));
    }
    psx::compat::LogWarn("game", "the game asked for a thread but all of them are in use; the request failed");
    return kInvalidThreadID;
}

i32 CloseTh(i32 thread) {
    const auto index = static_cast<usize>(static_cast<u32>(thread) & kThreadIndexMask);
    if (index == 0 || index >= kMaxThreads) {
        return 0;
    }
    s_kernel.open[index] = false;
    s_kernel.resume_sites[index] = 0;
    return 1;
}

i32 ChangeTh(i32 thread) {
    const auto index = static_cast<usize>(static_cast<u32>(thread) & kThreadIndexMask);
    if (index >= kMaxThreads || (index != 0 && !s_kernel.open[index])) {
        return 0;
    }
    SwitchTo(static_cast<int>(index));
    return 1;
}

i32 Exec(struct EXEC* header, [[maybe_unused]] i32 argc, [[maybe_unused]] char** argv) {
    constexpr uptr kHeaderToExec = offsetof(psx::ExecHeader, pc0);
    const auto* exec_header = reinterpret_cast<const psx::ExecHeader*>(reinterpret_cast<uptr>(header) - kHeaderToExec);
    if (s_kernel.program_runner == nullptr) {
        return 0;
    }
    return s_kernel.program_runner(*exec_header);
}

u32 GetSp(void) {
    return 0;
}

u32 SetSp([[maybe_unused]] u32 sp) {
    return 0;
}

void FlushCache(void) {}
}
// NOLINTEND(readability-identifier-naming)
