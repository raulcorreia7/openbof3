#include <engine/core/clock.hpp>
#include <engine/sim/studio/pie_coordinator.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sim::studio {

namespace {

struct PromotedChange {
    DocObjectId object_id{};
    u32 prop_index = 0u;
    Opt<DocPropertyValue> value{};
};

void CollectObjectDiffs(DocObjectId id, const DocObject& initial_obj, const DocObject& play_obj,
                        std::vector<PromotedChange>& out) {
    for (const auto& [prop_index, play_val] : play_obj.properties) {
        const auto init_it = initial_obj.properties.find(prop_index);
        if (init_it == initial_obj.properties.end() || init_it->second != play_val) {
            out.push_back(PromotedChange{id, prop_index, play_val});
        }
    }
    for (const auto& [prop_index, init_val] : initial_obj.properties) {
        (void)init_val;
        if (!play_obj.properties.contains(prop_index)) {
            out.push_back(PromotedChange{id, prop_index, std::nullopt});
        }
    }
}

} // namespace

ScopedResimulation::ScopedResimulation(PieCoordinator& coordinator) noexcept : m_coordinator(&coordinator) {
    m_coordinator->BeginResimulation();
}

ScopedResimulation::~ScopedResimulation() noexcept {
    if (m_coordinator != nullptr) m_coordinator->EndResimulation();
}

bool PieCoordinator::StartPlay(const DocumentStore& edit_store) {
    return StartSession(edit_store, PieMode::Play);
}

bool PieCoordinator::StartSimulate(const DocumentStore& edit_store) {
    return StartSession(edit_store, PieMode::Simulate);
}

bool PieCoordinator::StartSession(const DocumentStore& edit_store, PieMode target_mode) {
    if (m_mode != PieMode::Edit) return false;
    m_initial_snapshot = edit_store.CloneSnapshot();
    m_play_store = edit_store.CloneSnapshot();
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
    m_play_store.reset();
    m_initial_snapshot.reset();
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
    if (!m_play_store.has_value()) {
        m_pending_patches.clear();
        return 0u;
    }
    if (m_pending_patches.empty()) return 0u;

    std::vector<LivePatch> queued = std::move(m_pending_patches);
    m_pending_patches.clear();

    usize applied = 0u;
    for (LivePatch& patch : queued) {
        if (m_play_store->SetProperty(patch.object_id, patch.prop_index, std::move(patch.value))) {
            ++applied;
        }
    }
    return applied;
}

PieStepResult PieCoordinator::StepFrame(f64 frame_dt_sec, f64 fixed_dt_sec) {
    if (m_mode == PieMode::Edit || m_mode == PieMode::Paused || !m_play_store.has_value()) {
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
        ++sim_ticks;
        ++m_total_sim_ticks;
    }

    const f64 alpha = std::clamp(m_accumulator_sec / fixed_dt_sec, 0.0, 1.0);
    return PieStepResult{sim_ticks, alpha, IsResimulating()};
}

bool PieCoordinator::KeepSimulationChanges(DocumentStore& edit_store) {
    if (!m_play_store.has_value() || !m_initial_snapshot.has_value()) return false;
    (void)ApplyPreSimPatches();

    std::vector<PromotedChange> changes{};
    for (const DocObjectId id : m_play_store->AllObjectIds()) {
        const DocObject* play_obj = m_play_store->FindObject(id);
        const DocObject* init_obj = m_initial_snapshot->FindObject(id);
        if (play_obj == nullptr || init_obj == nullptr || edit_store.FindObject(id) == nullptr) continue;
        CollectObjectDiffs(id, *init_obj, *play_obj, changes);
    }
    if (changes.empty()) return false;

    if (!edit_store.BeginTransaction("Keep Simulation Changes")) return false;
    for (PromotedChange& change : changes) {
        if (change.value.has_value()) {
            (void)edit_store.SetProperty(change.object_id, change.prop_index, std::move(*change.value));
        } else {
            (void)edit_store.RevertProperty(change.object_id, change.prop_index);
        }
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
