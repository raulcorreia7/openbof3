#include <engine/core/clock.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sim::studio {

namespace {

struct PromotedPropertyChange {
    DocObjectId object_id{};
    u32 prop_index = 0u;
    Opt<DocPropertyValue> value{};
};

struct PromotedReparentChange {
    DocObjectId child_id{};
    DocObjectId new_parent_id{};
};

struct PromotedChanges {
    std::vector<PromotedPropertyChange> properties{};
    std::vector<PromotedReparentChange> reparents{};
    std::vector<DocObjectId> destroyed{};

    [[nodiscard]] bool Empty() const noexcept { return properties.empty() && reparents.empty() && destroyed.empty(); }
};

void CollectObjectDiffs(DocObjectId id, const DocObject& initial_obj, const DocObject& play_obj,
                        std::vector<PromotedPropertyChange>& out) {
    for (const auto& [prop_index, play_val] : play_obj.properties) {
        const auto init_it = initial_obj.properties.find(prop_index);
        if (init_it == initial_obj.properties.end() || init_it->second != play_val) {
            out.push_back(PromotedPropertyChange{id, prop_index, play_val});
        }
    }
    for (const auto& [prop_index, init_val] : initial_obj.properties) {
        (void)init_val;
        if (!play_obj.properties.contains(prop_index)) {
            out.push_back(PromotedPropertyChange{id, prop_index, std::nullopt});
        }
    }
}

// A reparent is promotable when the new parent is the root or still exists in the edit document.
[[nodiscard]] bool IsPromotableReparent(const DocumentStore& edit_store, const DocObject& initial_obj,
                                        const DocObject& play_obj) noexcept {
    if (play_obj.parent_id == initial_obj.parent_id) return false;
    return !play_obj.parent_id.Valid() || edit_store.FindObject(play_obj.parent_id) != nullptr;
}

// Diffs every object that existed when play started and still exists in the edit document.
[[nodiscard]] PromotedChanges CollectPromotedChanges(const DocumentStore& edit_store,
                                                     const DocumentStore& initial_snapshot,
                                                     const DocumentStore& play_store) {
    PromotedChanges changes{};
    for (const DocObjectId id : initial_snapshot.AllObjectIds()) {
        const DocObject* init_obj = initial_snapshot.FindObject(id);
        if (init_obj == nullptr || edit_store.FindObject(id) == nullptr) continue;
        const DocObject* play_obj = play_store.FindObject(id);
        if (play_obj == nullptr) {
            changes.destroyed.push_back(id);
            continue;
        }
        CollectObjectDiffs(id, *init_obj, *play_obj, changes.properties);
        if (IsPromotableReparent(edit_store, *init_obj, *play_obj)) {
            changes.reparents.push_back(PromotedReparentChange{id, play_obj->parent_id});
        }
    }
    return changes;
}

void ApplyPromotedChanges(DocumentStore& edit_store, PromotedChanges& changes) {
    for (PromotedPropertyChange& change : changes.properties) {
        if (change.value.has_value()) {
            (void)edit_store.SetProperty(change.object_id, change.prop_index, std::move(*change.value));
        } else {
            (void)edit_store.RevertProperty(change.object_id, change.prop_index);
        }
    }
    for (const PromotedReparentChange& rep : changes.reparents) {
        (void)edit_store.ReparentObject(rep.child_id, rep.new_parent_id);
    }
    for (const DocObjectId dead_id : changes.destroyed) {
        (void)edit_store.DestroyObject(dead_id);
    }
}

} // namespace

const char* PieModeName(PieMode mode) noexcept {
    static constexpr std::array<const char*, 4u> kNames{"edit", "play", "simulate", "paused"};
    const auto index = static_cast<usize>(std::to_underlying(mode));
    return index < kNames.size() ? kNames[index] : kNames[0];
}

ScopedResimulation::ScopedResimulation(PieCoordinator& coordinator) noexcept
    : m_coordinator(&coordinator), m_sim_guard(coordinator.PlayRewind()) {
    m_coordinator->BeginResimulation();
}

ScopedResimulation::~ScopedResimulation() noexcept {
    if (m_coordinator != nullptr) m_coordinator->EndResimulation();
}

bool PieCoordinator::StartPlay(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg) {
    if (m_mode != PieMode::Edit) return false;
    auto session = std::make_unique<PlaySession>();
    session->runtime = std::make_unique<sim::SimRuntime>();
    session->rewind = sim::RewindBuffer(rewind_cfg);
    session->initial_snapshot = edit_store.CloneSnapshot();
    session->play_store = edit_store.CloneSnapshot();

    m_session = std::move(session);
    m_pending_patches.clear();
    m_accumulator_sec = 0.0;
    m_total_sim_ticks = 0u;
    m_resimulation_depth = 0u;
    m_mode = PieMode::Play;
    m_resume_mode = PieMode::Play;
    return true;
}

// Simulate is Play with the camera already ejected: same isolated session, Simulate resume mode.
bool PieCoordinator::StartSimulate(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg) {
    return StartPlay(edit_store, rewind_cfg) && Eject();
}

bool PieCoordinator::Eject() noexcept {
    if (m_mode != PieMode::Play) return false;
    m_mode = PieMode::Simulate;
    m_resume_mode = PieMode::Simulate;
    return true;
}

bool PieCoordinator::Possess() noexcept {
    if (m_mode != PieMode::Simulate) return false;
    m_mode = PieMode::Play;
    m_resume_mode = PieMode::Play;
    return true;
}

bool PieCoordinator::Pause() noexcept {
    if (m_mode != PieMode::Play && m_mode != PieMode::Simulate) return false;
    m_resume_mode = m_mode;
    m_mode = PieMode::Paused;
    return true;
}

bool PieCoordinator::Resume() noexcept {
    if (m_mode != PieMode::Paused) return false;
    m_mode = m_resume_mode;
    return true;
}

f64 PieCoordinator::Stop() noexcept {
    core::FrameClock teardown_clock{};
    m_session.reset();
    m_pending_patches.clear();
    m_accumulator_sec = 0.0;
    m_total_sim_ticks = 0u;
    m_resimulation_depth = 0u;
    m_mode = PieMode::Edit;
    m_resume_mode = PieMode::Play;
    return teardown_clock.Tick() * kMillisecondsPerSecond;
}

void PieCoordinator::QueueLivePatch(LivePatch patch) {
    m_pending_patches.push_back(std::move(patch));
}

usize PieCoordinator::ApplyPreSimPatches() {
    if (!m_session) {
        m_pending_patches.clear();
        return 0u;
    }
    if (m_pending_patches.empty()) return 0u;

    std::vector<LivePatch> queued = std::move(m_pending_patches);
    m_pending_patches.clear();

    usize applied = 0u;
    for (LivePatch& patch : queued) {
        if (m_session->play_store.SetProperty(patch.object_id, patch.prop_index, std::move(patch.value))) {
            ++applied;
        }
    }
    return applied;
}

PieStepResult PieCoordinator::StepFrame(f64 frame_dt_sec, f64 fixed_dt_sec) {
    if (m_mode == PieMode::Edit || m_mode == PieMode::Paused || !m_session) {
        const f64 alpha = (m_mode == PieMode::Paused && std::isfinite(fixed_dt_sec) && fixed_dt_sec > 0.0)
                              ? std::clamp(m_accumulator_sec / fixed_dt_sec, 0.0, 1.0)
                              : 1.0;
        return PieStepResult{0u, alpha, IsResimulating()};
    }
    if (!std::isfinite(fixed_dt_sec) || fixed_dt_sec <= 0.0) {
        return PieStepResult{0u, 1.0, IsResimulating()};
    }

    (void)ApplyPreSimPatches();

    const f64 clamped_dt =
        (std::isfinite(frame_dt_sec) && frame_dt_sec > 0.0) ? std::min(frame_dt_sec, kMaxFrameDtSec) : 0.0;
    m_accumulator_sec += clamped_dt;

    u32 sim_ticks = 0u;
    while (m_accumulator_sec >= fixed_dt_sec) {
        m_accumulator_sec -= fixed_dt_sec;
        if (m_session->runtime) {
            m_session->runtime->BeginFrame(fixed_dt_sec);
            m_session->runtime->Tick(fixed_dt_sec);
            m_session->runtime->EndFrame();
        }
        ++sim_ticks;
        ++m_total_sim_ticks;
    }

    const f64 alpha = std::clamp(m_accumulator_sec / fixed_dt_sec, 0.0, 1.0);
    return PieStepResult{sim_ticks, alpha, IsResimulating()};
}

bool PieCoordinator::KeepSimulationChanges(DocumentStore& edit_store) {
    if (!m_session) return false;
    (void)ApplyPreSimPatches();

    PromotedChanges changes = CollectPromotedChanges(edit_store, m_session->initial_snapshot, m_session->play_store);
    if (changes.Empty()) return false;

    if (!edit_store.BeginTransaction("Keep Simulation Changes")) return false;
    ApplyPromotedChanges(edit_store, changes);
    return edit_store.CommitTransaction();
}

void PieCoordinator::BeginResimulation() noexcept {
    ++m_resimulation_depth;
}

void PieCoordinator::EndResimulation() noexcept {
    if (m_resimulation_depth > 0u) --m_resimulation_depth;
}

} // namespace sim::studio
