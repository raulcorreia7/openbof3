#include <bof3/sim/world/phase_stack.hpp>

#include <algorithm>

namespace bof3::sim_world {
namespace {

[[nodiscard]] constexpr bool CanPushOverlay(GamePhase from, GamePhase to) noexcept {
    switch (from) {
    case GamePhase::Title:
        return to == GamePhase::Dialogue || to == GamePhase::Cutscene;
    case GamePhase::Field:
        return to == GamePhase::Dialogue || to == GamePhase::Shop || to == GamePhase::Battle || to == GamePhase::Camp ||
               to == GamePhase::Cutscene || to == GamePhase::Fishing || to == GamePhase::FairyVillage;
    case GamePhase::WorldMap:
        return to == GamePhase::Dialogue || to == GamePhase::Battle || to == GamePhase::Camp ||
               to == GamePhase::Fishing || to == GamePhase::FairyVillage || to == GamePhase::Cutscene;
    case GamePhase::Camp:
        return to == GamePhase::Dialogue || to == GamePhase::Shop || to == GamePhase::Cutscene;
    case GamePhase::FairyVillage:
        return to == GamePhase::Dialogue || to == GamePhase::Shop || to == GamePhase::Camp || to == GamePhase::Cutscene;
    case GamePhase::Fishing:
        return to == GamePhase::Dialogue || to == GamePhase::Shop || to == GamePhase::Cutscene;
    case GamePhase::Shop:
        return to == GamePhase::Dialogue;
    case GamePhase::Battle:
        return to == GamePhase::Dialogue || to == GamePhase::Cutscene;
    case GamePhase::Cutscene:
        return to == GamePhase::Dialogue || to == GamePhase::Battle;
    case GamePhase::Dialogue:
    case GamePhase::Ending:
        return false;
    }
    return false;
}

[[nodiscard]] constexpr bool CanReplacePhase(GamePhase from, GamePhase to) noexcept {
    if (from == to) return true;
    switch (from) {
    case GamePhase::Title:
        return to == GamePhase::Field || to == GamePhase::WorldMap || to == GamePhase::Cutscene;
    case GamePhase::Field:
        return to == GamePhase::WorldMap || to == GamePhase::Camp || to == GamePhase::Fishing ||
               to == GamePhase::FairyVillage || to == GamePhase::Cutscene || to == GamePhase::Ending ||
               to == GamePhase::Title;
    case GamePhase::WorldMap:
        return to == GamePhase::Field || to == GamePhase::Camp || to == GamePhase::Fishing ||
               to == GamePhase::FairyVillage || to == GamePhase::Cutscene || to == GamePhase::Title;
    case GamePhase::Camp:
        return to == GamePhase::Field || to == GamePhase::WorldMap || to == GamePhase::Cutscene ||
               to == GamePhase::Title;
    case GamePhase::Fishing:
        return to == GamePhase::Field || to == GamePhase::WorldMap;
    case GamePhase::FairyVillage:
        return to == GamePhase::Field || to == GamePhase::WorldMap || to == GamePhase::Camp;
    case GamePhase::Battle:
        return to == GamePhase::Title || to == GamePhase::Field || to == GamePhase::WorldMap ||
               to == GamePhase::Cutscene || to == GamePhase::Ending;
    case GamePhase::Cutscene:
        return to == GamePhase::Field || to == GamePhase::WorldMap || to == GamePhase::Battle ||
               to == GamePhase::Ending || to == GamePhase::Title;
    case GamePhase::Ending:
        return to == GamePhase::Title;
    case GamePhase::Dialogue:
    case GamePhase::Shop:
        return false;
    }
    return false;
}

} // namespace

StrView GamePhaseName(GamePhase phase) noexcept {
    switch (phase) {
    case GamePhase::Title:
        return "Title";
    case GamePhase::Field:
        return "Field";
    case GamePhase::Dialogue:
        return "Dialogue";
    case GamePhase::Camp:
        return "Camp";
    case GamePhase::Shop:
        return "Shop";
    case GamePhase::Battle:
        return "Battle";
    case GamePhase::WorldMap:
        return "WorldMap";
    case GamePhase::Fishing:
        return "Fishing";
    case GamePhase::FairyVillage:
        return "FairyVillage";
    case GamePhase::Cutscene:
        return "Cutscene";
    case GamePhase::Ending:
        return "Ending";
    }
    return "Unknown";
}

PhaseStack::PhaseStack(GamePhase root_phase, u32 root_context_id, usize max_depth)
    : m_max_depth(max_depth > 0u ? max_depth : kDefaultMaxDepth) {
    Reset(root_phase, root_context_id);
}

void PhaseStack::Reset(GamePhase root_phase, u32 root_context_id) {
    m_entries.clear();
    m_entries.push_back(PhaseEntry{.phase = root_phase, .context_id = root_context_id, .flags = 0u});
}

PhaseTransitionValidation PhaseStack::Query(const PhaseTransitionRequest& req) const noexcept {
    if (m_entries.empty()) {
        return PhaseTransitionValidation{.allowed = false, .reason = PhaseRejectReason::EmptyStack};
    }
    const GamePhase cur = m_entries.back().phase;

    if (req.op == PhaseTransitionOp::Pop) {
        if (m_entries.size() <= 1u) {
            return PhaseTransitionValidation{
                .allowed = false,
                .reason = PhaseRejectReason::CannotPopRoot,
                .from_phase = cur,
                .to_phase = cur,
            };
        }
        return PhaseTransitionValidation{
            .allowed = true,
            .reason = PhaseRejectReason::None,
            .from_phase = cur,
            .to_phase = m_entries[m_entries.size() - 2u].phase,
        };
    }

    if (req.op == PhaseTransitionOp::Push) {
        if (m_entries.size() >= m_max_depth) {
            return PhaseTransitionValidation{
                .allowed = false,
                .reason = PhaseRejectReason::MaxDepthReached,
                .from_phase = cur,
                .to_phase = req.target_phase,
            };
        }
        if (cur == req.target_phase) {
            return PhaseTransitionValidation{
                .allowed = false,
                .reason = PhaseRejectReason::DuplicateOverlay,
                .from_phase = cur,
                .to_phase = req.target_phase,
            };
        }
        if (!CanPushOverlay(cur, req.target_phase)) {
            return PhaseTransitionValidation{
                .allowed = false,
                .reason = PhaseRejectReason::InvalidTransition,
                .from_phase = cur,
                .to_phase = req.target_phase,
            };
        }
        return PhaseTransitionValidation{
            .allowed = true,
            .reason = PhaseRejectReason::None,
            .from_phase = cur,
            .to_phase = req.target_phase,
        };
    }

    // Replace top entry.
    if (!CanReplacePhase(cur, req.target_phase)) {
        return PhaseTransitionValidation{
            .allowed = false,
            .reason = PhaseRejectReason::InvalidTransition,
            .from_phase = cur,
            .to_phase = req.target_phase,
        };
    }
    return PhaseTransitionValidation{
        .allowed = true,
        .reason = PhaseRejectReason::None,
        .from_phase = cur,
        .to_phase = req.target_phase,
    };
}

PhaseTransitionDelta PhaseStack::Execute(const PhaseTransitionRequest& req) {
    const PhaseTransitionValidation val = Query(req);
    if (!val.allowed) {
        return PhaseTransitionDelta{
            .executed = false,
            .reject_reason = val.reason,
            .op = req.op,
            .previous_phase = val.from_phase,
            .current_phase = val.from_phase,
            .stack_depth = m_entries.size(),
        };
    }

    const GamePhase prev = m_entries.back().phase;
    if (req.op == PhaseTransitionOp::Push) {
        m_entries.push_back(PhaseEntry{.phase = req.target_phase, .context_id = req.context_id, .flags = req.flags});
    } else if (req.op == PhaseTransitionOp::Pop) {
        m_entries.pop_back();
    } else {
        m_entries.back() = PhaseEntry{.phase = req.target_phase, .context_id = req.context_id, .flags = req.flags};
    }

    return PhaseTransitionDelta{
        .executed = true,
        .reject_reason = PhaseRejectReason::None,
        .op = req.op,
        .previous_phase = prev,
        .current_phase = m_entries.back().phase,
        .stack_depth = m_entries.size(),
    };
}

GamePhase PhaseStack::Current() const noexcept {
    return m_entries.empty() ? GamePhase::Title : m_entries.back().phase;
}

const PhaseEntry& PhaseStack::Top() const noexcept {
    static constexpr PhaseEntry kFallback{};
    return m_entries.empty() ? kFallback : m_entries.back();
}

bool PhaseStack::Contains(GamePhase phase) const noexcept {
    return std::ranges::any_of(m_entries, [phase](const PhaseEntry& e) { return e.phase == phase; });
}

} // namespace bof3::sim_world
