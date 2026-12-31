#pragma once

// Dual-world Play-In-Editor (PIE) coordinator managing isolated PlaySession
// (SimRuntime + RewindBuffer + isolated DocumentStore), Eject/Possess transitions,
// PRE_SIM live patch injection, Fiedler fixed-dt stepping, single-transaction
// KeepSimulationChanges promotion, and rewind resimulation suppression.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>
#include <engine/sim/studio/document_store.hpp>

#include <memory>
#include <vector>

namespace sim::studio {

enum class PieMode : u8 {
    Edit = 0u,
    Play,
    Simulate,
    Paused,
};

// Stable lowercase mode name for logs and editor JSON ("edit", "play", "simulate", "paused").
[[nodiscard]] const char* PieModeName(PieMode mode) noexcept;

struct LivePatch {
    DocObjectId object_id{};
    u32 prop_index = 0u;
    DocPropertyValue value{};
};

struct PieStepResult {
    u32 sim_ticks = 0u;
    f64 render_alpha = 1.0;
    bool resimulating = false;
};

struct PlaySession {
    std::unique_ptr<sim::SimRuntime> runtime{};
    sim::RewindBuffer rewind{};
    DocumentStore play_store{};
    DocumentStore initial_snapshot{};
};

class PieCoordinator;

class ScopedResimulation {
public:
    explicit ScopedResimulation(PieCoordinator& coordinator) noexcept;
    ~ScopedResimulation() noexcept;

    ScopedResimulation(const ScopedResimulation&) = delete;
    ScopedResimulation& operator=(const ScopedResimulation&) = delete;
    ScopedResimulation(ScopedResimulation&&) = delete;
    ScopedResimulation& operator=(ScopedResimulation&&) = delete;

private:
    PieCoordinator* m_coordinator = nullptr;
    sim::ScopedResimulation m_sim_guard;
};

class PieCoordinator {
public:
    static constexpr f64 kDefaultFixedDtSec = 1.0 / 60.0;
    static constexpr f64 kMaxFrameDtSec = 0.25;
    static constexpr f64 kMillisecondsPerSecond = 1000.0;

    PieCoordinator() = default;

    bool StartPlay(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg = {});
    bool StartSimulate(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg = {});

    bool Eject() noexcept;
    bool Possess() noexcept;
    bool Pause() noexcept;
    bool Resume() noexcept;
    f64 Stop() noexcept;

    void QueueLivePatch(LivePatch patch);
    usize ApplyPreSimPatches();

    PieStepResult StepFrame(f64 frame_dt_sec, f64 fixed_dt_sec = kDefaultFixedDtSec);
    bool KeepSimulationChanges(DocumentStore& edit_store);

    void BeginResimulation() noexcept;
    void EndResimulation() noexcept;
    [[nodiscard]] bool IsResimulating() const noexcept { return m_resimulation_depth > 0u; }

    [[nodiscard]] PieMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] bool IsActive() const noexcept { return m_mode != PieMode::Edit; }
    [[nodiscard]] bool IsStudioCameraActive() const noexcept {
        return m_mode == PieMode::Edit || m_mode == PieMode::Simulate;
    }
    [[nodiscard]] PlaySession* Session() noexcept { return m_session.get(); }
    [[nodiscard]] const PlaySession* Session() const noexcept { return m_session.get(); }
    [[nodiscard]] sim::SimRuntime* PlayRuntime() noexcept { return m_session ? m_session->runtime.get() : nullptr; }
    [[nodiscard]] const sim::SimRuntime* PlayRuntime() const noexcept {
        return m_session ? m_session->runtime.get() : nullptr;
    }
    [[nodiscard]] sim::RewindBuffer* PlayRewind() noexcept { return m_session ? &m_session->rewind : nullptr; }
    [[nodiscard]] const sim::RewindBuffer* PlayRewind() const noexcept {
        return m_session ? &m_session->rewind : nullptr;
    }
    [[nodiscard]] DocumentStore* PlayStore() noexcept { return m_session ? &m_session->play_store : nullptr; }
    [[nodiscard]] const DocumentStore* PlayStore() const noexcept {
        return m_session ? &m_session->play_store : nullptr;
    }
    [[nodiscard]] u64 TotalSimTicks() const noexcept { return m_total_sim_ticks; }
    [[nodiscard]] usize PendingPatchCount() const noexcept { return m_pending_patches.size(); }

private:
    PieMode m_mode = PieMode::Edit;
    PieMode m_resume_mode = PieMode::Play;
    std::unique_ptr<PlaySession> m_session{};
    std::vector<LivePatch> m_pending_patches{};
    f64 m_accumulator_sec = 0.0;
    u64 m_total_sim_ticks = 0u;
    u32 m_resimulation_depth = 0u;
};

} // namespace sim::studio
