#pragma once

// Deterministic route/replay script parser, player, canonical input recorder,
// and per-tick oracle golden digest comparator. Pure portable simulation code
// (zero host filesystem I/O, zero game-specific tokens).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/input_frame.hpp>

#include <functional>
#include <vector>

namespace sim {

class GameHost;

enum class ReplayOp : core::u8 {
    WaitAt = 0,
    WaitTicks,
    WaitMode,
    WaitArea,
    WaitImage,
    WaitDisplay,
    Press,
    Release,
    Hold,
    PressEvery,
    Walk,
    Shot,
    DevCommand,
    Expect,
    CardSave,
};

struct ReplayExpectation {
    core::Str mode;
    core::Str area;
    core::Str event_name;
    bool expect_no_crash = false;
};

struct ReplayStatement {
    ReplayOp op = ReplayOp::WaitTicks;
    core::usize line = 0u;
    core::usize step_index = 0u;
    core::u32 button_mask = HostInputNone;
    core::u64 amount = 0u;
    core::u64 period = 0u;
    core::u64 timeout = 0u;
    core::Str target;
    ReplayExpectation expect{};

    [[nodiscard]] core::Opt<core::StrView> Command() const noexcept {
        if (op == ReplayOp::DevCommand) return target;
        if (op == ReplayOp::CardSave) return "card_save";
        return {};
    }
};

struct ReplayScript {
    core::Str header_tag;
    core::Str header_rules;
    std::vector<core::Str> required_rules;
    std::vector<core::Str> steps{"boot"};
    std::vector<ReplayStatement> statements;
};

struct ReplayWorldView {
    core::u64 tick = 0u;
    core::StrView mode{};
    core::StrView area{};
    core::StrView last_event{};
    const GameHost* host = nullptr;
};

struct ReplayTickAction {
    CanonicalInputFrame input{};
    std::vector<core::Str> dev_commands;
    std::vector<core::Str> shots;
    bool finished = false;
    bool failed = false;
    core::Str failure_reason;
};

struct ReplayTickView {
    CanonicalInputFrame input{};
    // The span from the first to the last command or shot may include intervening button and wait statements.
    core::Span<const ReplayStatement> issued;
    bool finished = false;
    bool failed = false;
    core::StrView failure_reason;
};

struct ReplayRecordedSpan {
    core::u64 start_tick = 0u;
    core::u64 duration = 0u;
    core::u32 held_mask = HostInputNone;
    core::u32 pressed_edges = HostInputNone;
};

struct GoldenDiffResult {
    bool matched = true;
    core::u64 compared_ticks = 0u;
    core::u64 diverging_tick = 0u;
    core::Str field_name;
    core::Str expected_value;
    core::Str actual_value;
    core::Str summary;
};

using ReplayIncludeResolver = std::function<core::Opt<core::Str>(core::StrView include_name)>;

// Parses logical button names, chords (`a+b`), and classic pad button aliases.
[[nodiscard]] core::Opt<core::u32> ParseReplayButtonToken(core::StrView token) noexcept;

// Formats a logical button bitmask into space-separated canonical button names.
[[nodiscard]] core::Str FormatReplayButtonMask(core::u32 mask);

// Parses `# <tag>-replay-v1` route/replay scripts (including legacy pad routes and includes).
[[nodiscard]] core::Expected<ReplayScript, core::Str>
ParseReplayScript(core::StrView text, const ReplayIncludeResolver& include_resolver = {});

class ReplayPlayer {
public:
    ReplayPlayer() = default;
    explicit ReplayPlayer(ReplayScript script);

    void Reset(ReplayScript script);
    [[nodiscard]] ReplayTickAction StepTick(const ReplayWorldView& world);
    // Borrowed results are valid until reset, move or destruction of this player.
    [[nodiscard]] ReplayTickView StepTickView(const ReplayWorldView& world) &;
    // At a host frame limit, check trailing waits and assertions without executing another tick.
    void Finish(const ReplayWorldView& world);

    [[nodiscard]] bool Active() const noexcept { return !m_script.statements.empty(); }
    [[nodiscard]] bool Finished() const noexcept { return m_finished; }
    [[nodiscard]] bool Failed() const noexcept { return m_failed; }
    [[nodiscard]] core::StrView FailureReason() const noexcept { return m_failure_reason; }
    [[nodiscard]] core::u64 CurrentTick() const noexcept { return m_tick; }
    [[nodiscard]] core::StrView CurrentStepName() const noexcept;
    [[nodiscard]] const ReplayScript& Script() const noexcept { return m_script; }

private:
    enum class TickResult : core::u8 { Advance, Wait, AdvanceAfterTick };
    [[nodiscard]] TickResult StepStatement(const ReplayStatement& stmt, const ReplayWorldView& world,
                                           ReplayTickView& action);
    [[nodiscard]] TickResult StepButtons(const ReplayStatement& stmt, const ReplayWorldView& world,
                                         CanonicalInputFrame& input);
    [[nodiscard]] TickResult StepWait(const ReplayStatement& stmt, const ReplayWorldView& world);
    [[nodiscard]] bool WaitingForEvent(const ReplayStatement& stmt, const ReplayWorldView& world);
    [[nodiscard]] static bool MatchesEvent(const ReplayStatement& stmt, const ReplayWorldView& world);
    [[nodiscard]] static bool CheckExpectation(const ReplayStatement& stmt, const ReplayWorldView& world,
                                               core::Str& out_error);
    void FailAt(const ReplayStatement& stmt, core::StrView detail);

    ReplayScript m_script{};
    core::usize m_pc = 0u;
    core::u64 m_tick = 0u;
    core::u64 m_op_start_tick = 0u;
    bool m_op_started = false;
    core::u32 m_persistent_held = HostInputNone;
    core::u32 m_prev_held = HostInputNone;
    bool m_finished = false;
    bool m_failed = false;
    core::Str m_failure_reason;
};

class ReplayRecorder {
public:
    void Clear() noexcept;
    void RecordTick(const CanonicalInputFrame& frame);

    [[nodiscard]] core::u64 TotalTicks() const noexcept { return m_total_ticks; }
    [[nodiscard]] core::Span<const ReplayRecordedSpan> Spans() const noexcept { return m_spans; }
    [[nodiscard]] core::Span<const CanonicalInputFrame> Frames() const noexcept { return m_frames; }

    // Formats recorded spans into a human-readable `# <header_tag>` replay script.
    [[nodiscard]] core::Str FormatScript(core::StrView header_tag = "engine-replay-v1", core::StrView rules = {}) const;

private:
    std::vector<ReplayRecordedSpan> m_spans;
    std::vector<CanonicalInputFrame> m_frames;
    core::u64 m_total_ticks = 0u;
};

// Lossless binary container for full CanonicalInputFrame streams (including quantized axes & GUI actions).
[[nodiscard]] std::vector<core::byte> EncodeCanonicalReplayLog(core::Span<const CanonicalInputFrame> frames);
[[nodiscard]] core::Expected<std::vector<CanonicalInputFrame>, core::Str>
DecodeCanonicalReplayLog(core::ByteSpan encoded);

// Extracts a top-level JSON field value (scalar or string) from a flat oracle digest line.
[[nodiscard]] core::Opt<core::StrView> ExtractOracleJsonField(core::StrView json_line, core::StrView key) noexcept;
[[nodiscard]] core::Opt<core::Str> ExtractOracleString(core::StrView json, core::StrView key);

void QueryLiveReplayWorld(const GameHost* host, const HostBridge& bridge, core::Str& mode, core::Str& area);

// Compares a single tick's oracle NDJSON digest against its expected golden line.
[[nodiscard]] bool CompareGoldenDigestLine(core::u64 tick, core::StrView expected_json, core::StrView actual_json,
                                           GoldenDiffResult& out);

// Compares two complete NDJSON oracle digest logs, reporting the exact first-diverging tick and field.
[[nodiscard]] GoldenDiffResult CompareGoldenDigestLogs(core::StrView expected_ndjson, core::StrView actual_ndjson);

} // namespace sim
