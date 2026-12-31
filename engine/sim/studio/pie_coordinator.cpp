#include <engine/core/clock.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include <algorithm>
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

} // namespace

ScopedResimulation::ScopedResimulation(PieCoordinator& coordinator) noexcept
    : m_coordinator(&coordinator), m_sim_guard(coordinator.PlayRewind()) {
    m_coordinator->BeginResimulation();
}

ScopedResimulation::~ScopedResimulation() noexcept {
    if (m_coordinator != nullptr) m_coordinator->EndResimulation();
}

bool PieCoordinator::StartPlay(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg) {
    return StartSession(edit_store, PieMode::Play, rewind_cfg);
}

bool PieCoordinator::StartSimulate(const DocumentStore& edit_store, sim::RewindConfig rewind_cfg) {
    return StartSession(edit_store, PieMode::Simulate, rewind_cfg);
}

bool PieCoordinator::StartSession(const DocumentStore& edit_store, PieMode target_mode, sim::RewindConfig rewind_cfg) {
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
    m_mode = target_mode;
    m_resume_mode = target_mode;
    return true;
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

    const DocumentStore& play_store = m_session->play_store;
    const DocumentStore& initial_snapshot = m_session->initial_snapshot;

    std::vector<PromotedPropertyChange> prop_changes{};
    std::vector<PromotedReparentChange> reparent_changes{};
    std::vector<DocObjectId> destroyed_ids{};

    for (const DocObjectId id : initial_snapshot.AllObjectIds()) {
        if (edit_store.FindObject(id) == nullptr) continue;
        const DocObject* init_obj = initial_snapshot.FindObject(id);
        const DocObject* play_obj = play_store.FindObject(id);
        if (init_obj == nullptr) continue;
        if (play_obj == nullptr) {
            destroyed_ids.push_back(id);
            continue;
        }
        CollectObjectDiffs(id, *init_obj, *play_obj, prop_changes);
        if (play_obj->parent_id != init_obj->parent_id &&
            (!play_obj->parent_id.Valid() || edit_store.FindObject(play_obj->parent_id) != nullptr)) {
            reparent_changes.push_back(PromotedReparentChange{id, play_obj->parent_id});
        }
    }
    if (prop_changes.empty() && reparent_changes.empty() && destroyed_ids.empty()) return false;

    if (!edit_store.BeginTransaction("Keep Simulation Changes")) return false;
    for (PromotedPropertyChange& change : prop_changes) {
        if (change.value.has_value()) {
            (void)edit_store.SetProperty(change.object_id, change.prop_index, std::move(*change.value));
        } else {
            (void)edit_store.RevertProperty(change.object_id, change.prop_index);
        }
    }
    for (const PromotedReparentChange& rep : reparent_changes) {
        (void)edit_store.ReparentObject(rep.child_id, rep.new_parent_id);
    }
    for (const DocObjectId dead_id : destroyed_ids) {
        (void)edit_store.DestroyObject(dead_id);
    }
    return edit_store.CommitTransaction();
}

void PieCoordinator::BeginResimulation() noexcept {
    ++m_resimulation_depth;
}

void PieCoordinator::EndResimulation() noexcept {
    if (m_resimulation_depth > 0u) --m_resimulation_depth;
}

} // namespace sim::studio
