#include <bof3/systems/script/actor_script_vm.hpp>

#include <array>

namespace bof3::script {
namespace internal {

constexpr u8 kGroupMask = 0xF0u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u8 kGrpFlow = 0x00u;
constexpr u8 kGrpWalkMin = 0x10u;
constexpr u8 kGrpRouteWait = 0x50u;
constexpr u8 kGrpFace = 0x60u;
constexpr u8 kGrpStage = 0x80u;
constexpr u8 kGrpSpawn = 0x90u;
constexpr u8 kGrpVar = 0xA0u;
constexpr u8 kGrpSound = 0xB0u;
constexpr u8 kGrpAppearance = 0xC0u;
constexpr u8 kGrpWait = 0xD0u;
constexpr u8 kGrpControl = 0xE0u;
constexpr u8 kGrpMotion = 0xF0u;
constexpr u8 kOpFlowSkipLabel = 0x0Au;
constexpr usize kLabelTableSize = 256u;
constexpr usize kMaxIndexedBytecodeSize = 65535u;

struct OpcodeMeta {
    u8 length = 1u;
};

struct OpcodeLengthRange {
    u8 first;
    u8 last;
    u8 length;
};

constexpr auto kOpcodeLengthRanges = std::to_array<OpcodeLengthRange>({
    // Flow (0x00..0x0F)
    {0x01u, 0x02u, 3u},
    {0x03u, 0x03u, 2u},
    {0x04u, 0x09u, 7u},
    {0x0Au, 0x0Au, 2u},
    {0x0Cu, 0x0Cu, 2u},
    {0x0Du, 0x0Du, 5u},
    {0x0Eu, 0x0Fu, 4u},
    // Stage (0x80..0x8F)
    {0x84u, 0x84u, 3u},
    {0x86u, 0x86u, 2u},
    {0x89u, 0x8Au, 3u},
    {0x8Cu, 0x8Cu, 2u},
    // Only the six helper slots in each bank take offsets.
    {0x90u, 0x95u, 3u},
    {0x98u, 0x9Du, 3u},
    // Sound (0xB0..0xBF)
    {0xB0u, 0xB5u, 2u},
    {0xB8u, 0xB8u, 4u},
    {0xB9u, 0xB9u, 3u},
    {0xBAu, 0xBBu, 5u},
    {0xBCu, 0xBCu, 5u},
    {0xBDu, 0xBDu, 4u},
    {0xBEu, 0xBEu, 2u},
    // Appearance (0xC0..0xCF default = 2, then overrides)
    {0xC0u, 0xCBu, 2u},
    {0xC0u, 0xC0u, 5u},
    {0xC1u, 0xC2u, 4u},
    {0xC3u, 0xC4u, 6u},
    {0xC6u, 0xC6u, 4u},
    {0xC8u, 0xC8u, 3u},
    {0xC7u, 0xC7u, 11u},
    {0xCBu, 0xCBu, 5u},
    // Wait (0xD0..0xDF)
    {0xD1u, 0xD1u, 5u},
    {0xD4u, 0xD4u, 8u},
    {0xD7u, 0xD7u, 2u},
    {0xDEu, 0xDEu, 2u},
    // Control (0xE0..0xEF)
    {0xE0u, 0xE0u, 2u},
    {0xE1u, 0xE2u, 3u},
    {0xE3u, 0xE3u, 2u},
    {0xE7u, 0xE8u, 2u},
    {0xE9u, 0xE9u, 9u},
    {0xEAu, 0xEAu, 5u},
    // Motion (0xF0..0xFF)
    {0xF2u, 0xF2u, 3u},
    {0xF3u, 0xF3u, 5u},
    {0xF4u, 0xF4u, 4u},
    {0xF6u, 0xF6u, 2u},
    {0xF7u, 0xF7u, 7u},
    {0xF8u, 0xF8u, 2u},
    {0xF9u, 0xF9u, 3u},
    {0xFAu, 0xFAu, 5u},
    {0xFEu, 0xFEu, 3u},
});

[[nodiscard]] consteval std::array<OpcodeMeta, kLabelTableSize> BuildOpcodeTable() noexcept {
    std::array<OpcodeMeta, kLabelTableSize> table{};
    for (usize i = 0u; i < kLabelTableSize; ++i) {
        const auto op = static_cast<u8>(i);
        const u8 len = (op & kGroupMask) == kGrpVar && (op & kVarIndexMask) <= 1u ? 2u : 1u;
        table[i] = OpcodeMeta{.length = len};
    }
    for (const OpcodeLengthRange& range : kOpcodeLengthRanges) {
        for (usize op = range.first; op <= range.last; ++op) {
            table[op] = OpcodeMeta{.length = range.length};
        }
    }
    return table;
}

inline constexpr std::array<OpcodeMeta, kLabelTableSize> kOpcodeTable = BuildOpcodeTable();

// Labels and dispatch must agree on the extra route row and attachment operands.
[[nodiscard]] usize InstructionLength(Span<const u8> code, usize pc) noexcept {
    const u8 op = code[pc];
    constexpr u8 kOpFlowRunScript = 0x0Eu;
    constexpr u8 kOpFlowRunTalk = 0x0Fu;
    constexpr u8 kOpMotSetActorMode = 0xF8u;
    constexpr u8 kBeginAtRow = 2u;
    constexpr u8 kAttach = 7u;
    constexpr usize kRunScriptFlagsOffset = 3u;
    constexpr usize kRunScriptBaseLen = 4u;
    constexpr usize kExtendedLen = 5u;
    if ((op == kOpFlowRunScript || op == kOpFlowRunTalk) && code.size() - pc >= kRunScriptBaseLen &&
        (code[pc + kRunScriptFlagsOffset] & kBeginAtRow) != 0u) {
        return kExtendedLen;
    }
    if (op == kOpMotSetActorMode && code.size() - pc >= 2u && code[pc + 1u] == kAttach) return kExtendedLen;
    return kOpcodeTable[op].length;
}

struct LabelTable {
    std::array<u16, kLabelTableSize> offsets{};
    bool built = false;
    bool usable = false;

    void EnsureBuilt(Span<const u8> code) noexcept;
    [[nodiscard]] Opt<u16> Lookup(Span<const u8> code, u8 label_id) noexcept;
};

void LabelTable::EnsureBuilt(Span<const u8> code) noexcept {
    if (built) return;
    built = true;
    if (code.size() < 2u || code.size() > kMaxIndexedBytecodeSize) return;
    usable = true;
    offsets.fill(0u);
    usize pc = 0u;
    while (pc < code.size()) {
        const u8 op = code[pc];
        if (op == kOpFlowSkipLabel) {
            if (pc + 1u < code.size()) {
                const u8 lbl = code[pc + 1u];
                if (offsets[lbl] == 0u) offsets[lbl] = static_cast<u16>(pc + 2u);
            }
            pc += 2u;
            continue;
        }
        pc += InstructionLength(code, pc);
    }
}

Opt<u16> LabelTable::Lookup(Span<const u8> code, u8 label_id) noexcept {
    EnsureBuilt(code);
    if (!usable) return std::nullopt;
    const u16 off = offsets[label_id];
    return off != 0u ? Opt<u16>{off} : std::nullopt;
}

bool ExecFlowWithLabels(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                        ActorStepOutcome& out, LabelTable& labels);

} // namespace internal

bool ActorScriptVM::DispatchHighGroup(Span<const u8> bytecode, u8 group, u8 op, ActorScriptState& state,
                                      ActorScriptHost& host, ActorStepOutcome& out) {
    switch (group) {
    case internal::kGrpSound:
        return ExecSound(bytecode, op, state, host);
    case internal::kGrpAppearance:
        return ExecAppearance(bytecode, op, state, host, out);
    case internal::kGrpWait:
        return ExecWait(bytecode, op, state, host, out);
    case internal::kGrpControl:
        return ExecControl(bytecode, op, state, host, out);
    case internal::kGrpMotion:
        return ExecMotion(bytecode, op, state, host, out);
    default:
        ++state.pc;
        return true;
    }
}

bool ActorScriptVM::DispatchOp(Span<const u8> bytecode, u8 op, ActorScriptState& state, ActorScriptHost& host,
                               ActorStepOutcome& out) {
    const u8 group = op & internal::kGroupMask;
    if (group == internal::kGrpFlow) return ExecFlow(bytecode, op, state, host, out);
    if (group >= internal::kGrpWalkMin && group <= internal::kGrpRouteWait) {
        return ExecWalkAndWait(op, state, host, out);
    }
    if (group == internal::kGrpFace) return ExecFace(op, state, host);
    if (group == internal::kGrpStage) return ExecStage(bytecode, op, state, host, out);
    if (group == internal::kGrpSpawn) return ExecSpawn(bytecode, op, state, host, out);
    if (group == internal::kGrpVar) return ExecVar(bytecode, op, state, host, out);
    return DispatchHighGroup(bytecode, group, op, state, host, out);
}

Opt<u16> ActorScriptVM::FindLabel(Span<const u8> bytecode, u8 label_id) noexcept {
    internal::LabelTable labels{};
    return labels.Lookup(bytecode, label_id);
}

bool ActorScriptVM::ExecFlow(Span<const u8> code, u8 op, ActorScriptState& state, ActorScriptHost& host,
                             ActorStepOutcome& out) {
    internal::LabelTable labels{};
    return internal::ExecFlowWithLabels(code, op, state, host, out, labels);
}

ActorStepOutcome ActorScriptVM::Step(Span<const u8> bytecode, ActorScriptState& state, ActorScriptHost& host) {
    ActorStepOutcome out{};
    if (state.ended || bytecode.empty()) {
        out.ended = state.ended;
        return out;
    }
    if (bytecode.size() > internal::kMaxIndexedBytecodeSize) {
        state.ended = out.ended = true;
        return out;
    }
    if (state.wait_ticks > 0u) {
        if (state.moving) {
            state.position += state.velocity;
            if (state.wait_ticks == 1u) {
                state.moving = false;
                state.velocity = Vec3{0.0f};
            }
        }
        --state.wait_ticks;
        out.yielded = true;
        return out;
    }

    internal::LabelTable labels{};
    while (state.pc < bytecode.size() && out.ops_executed < kMaxOpsPerTick) {
        const usize pc = state.pc;
        const u8 op = bytecode[pc];
        ++out.ops_executed;
        if (host.hooks.on_opcode != nullptr) {
            const ActorHookDecision decision =
                host.hooks.on_opcode(host.hooks.userdata, bytecode, op, state, host, out);
            if (decision == ActorHookDecision::Yield) {
                out.yielded = true;
                break;
            }
            if (decision == ActorHookDecision::Handled) {
                if (state.ended) {
                    out.ended = true;
                    break;
                }
                continue;
            }
        }
        if (state.pc != pc) continue;
        const usize length = internal::InstructionLength(bytecode, pc);
        if (length > bytecode.size() - pc) {
            state.ended = out.ended = true;
            break;
        }
        // Non-flow handlers see a prefix ending at this instruction, so code.size()
        // is the next cursor even for records with optional operands.
        const bool cont = ((op & internal::kGroupMask) == internal::kGrpFlow)
                              ? internal::ExecFlowWithLabels(bytecode, op, state, host, out, labels)
                              : DispatchOp(bytecode.first(pc + length), op, state, host, out);
        if (!cont) break;
    }

    if (state.pc >= bytecode.size() && state.wait_ticks == 0u) {
        state.ended = true;
        out.ended = true;
    }
    if (!out.ended && out.ops_executed == kMaxOpsPerTick) out.yielded = true;
    return out;
}

} // namespace bof3::script
