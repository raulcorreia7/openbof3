#pragma once

// Pure headless C++23 Pushdown Phase Stack managing validated Push/Pop/Replace
// transitions across all 11 authentic BOF3 game phases.
// Zero GPU, audio device, filesystem, or bof3-decomp headers.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace bof3::sim_world {

using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

enum class GamePhase : u8 {
    Title = 0u,
    Field,
    Dialogue,
    Camp,
    Shop,
    Battle,
    WorldMap,
    Fishing,
    FairyVillage,
    Cutscene,
    Ending,
};

[[nodiscard]] StrView GamePhaseName(GamePhase phase) noexcept;

enum class PhaseTransitionOp : u8 {
    Push = 0u,
    Pop,
    Replace,
};

enum class PhaseRejectReason : u8 {
    None = 0u,
    EmptyStack,
    CannotPopRoot,
    InvalidTransition,
    MaxDepthReached,
    DuplicateOverlay,
};

struct PhaseEntry {
    GamePhase phase = GamePhase::Title;
    u32 context_id = 0u;
    u32 flags = 0u;

    [[nodiscard]] bool operator==(const PhaseEntry&) const noexcept = default;
};

struct PhaseTransitionRequest {
    PhaseTransitionOp op = PhaseTransitionOp::Push;
    GamePhase target_phase = GamePhase::Field;
    u32 context_id = 0u;
    u32 flags = 0u;
};

struct PhaseTransitionValidation {
    bool allowed = false;
    PhaseRejectReason reason = PhaseRejectReason::None;
    GamePhase from_phase = GamePhase::Title;
    GamePhase to_phase = GamePhase::Title;
};

struct PhaseTransitionDelta {
    bool executed = false;
    PhaseRejectReason reject_reason = PhaseRejectReason::None;
    PhaseTransitionOp op = PhaseTransitionOp::Push;
    GamePhase previous_phase = GamePhase::Title;
    GamePhase current_phase = GamePhase::Title;
    usize stack_depth = 0u;
};

class PhaseStack {
public:
    static constexpr usize kDefaultMaxDepth = 16u;

    explicit PhaseStack(GamePhase root_phase = GamePhase::Title, u32 root_context_id = 0u,
                        usize max_depth = kDefaultMaxDepth);

    void Reset(GamePhase root_phase = GamePhase::Title, u32 root_context_id = 0u);

    // Read-only transition validation with zero state mutation.
    [[nodiscard]] PhaseTransitionValidation Query(const PhaseTransitionRequest& req) const noexcept;

    // Executes a validated push/pop/replace transition; rejected requests leave stack untouched.
    [[nodiscard]] PhaseTransitionDelta Execute(const PhaseTransitionRequest& req);

    [[nodiscard]] GamePhase Current() const noexcept;
    [[nodiscard]] const PhaseEntry& Top() const noexcept;
    [[nodiscard]] usize Depth() const noexcept { return m_entries.size(); }
    [[nodiscard]] bool Contains(GamePhase phase) const noexcept;
    [[nodiscard]] Span<const PhaseEntry> Entries() const noexcept { return m_entries; }

private:
    std::vector<PhaseEntry> m_entries{};
    usize m_max_depth = kDefaultMaxDepth;
};

} // namespace bof3::sim_world
