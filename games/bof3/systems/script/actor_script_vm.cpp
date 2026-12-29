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

[[nodiscard]] consteval u8 ComputeOpcodeLength(u8 op) noexcept {
    const u8 group = op & kGroupMask;
    if (group == kGrpFlow) {
        if (op == 0x01u || op == 0x02u || op == 0x0Eu || op == 0x0Fu) return 3u;
        if (op == 0x03u || op == 0x0Au || op == 0x0Cu) return 2u;
        if (op >= 0x04u && op <= 0x09u) return 7u;
        if (op == 0x0Du) return 5u;
        return 1u;
    }
    if (group == kGrpStage) {
        if (op == 0x86u || op == 0x8Cu) return 2u;
        if (op == 0x84u || op == 0x89u || op == 0x8Au) return 3u;
        return 1u;
    }
    if (group == kGrpSpawn) return op == 0x9Fu ? 1u : 3u;
    if (group == kGrpVar) return (op & kVarIndexMask) <= 1u ? 2u : 1u;
    if (group == kGrpSound) {
        if ((op >= 0xB0u && op <= 0xB5u) || op == 0xBEu) return 2u;
        if (op == 0xB9u) return 3u;
        if (op == 0xB8u || op == 0xBCu || op == 0xBDu) return 4u;
        if (op == 0xBAu || op == 0xBBu) return 5u;
        return 1u;
    }
    if (group == kGrpAppearance) {
        if (op == 0xC0u) return 5u;
        if (op == 0xC1u || op == 0xC2u || op == 0xC6u) return 4u;
        if (op == 0xC3u || op == 0xC4u) return 6u;
        if (op == 0xC8u) return 3u;
        if (op == 0xCCu || op == 0xCDu || op == 0xCEu) return 1u;
        return 2u;
    }
    if (group == kGrpWait) return op == 0xDEu ? 2u : 1u;
    if (group == kGrpControl) {
        if (op == 0xE0u) return 2u;
        if (op == 0xE1u || op == 0xE2u) return 3u;
        return 1u;
    }
    if (group == kGrpMotion) {
        if (op == 0xF6u || op == 0xF8u) return 2u;
        if (op == 0xF7u) return 4u;
        return 1u;
    }
    return 1u;
}

[[nodiscard]] consteval std::array<OpcodeMeta, kLabelTableSize> BuildOpcodeTable() noexcept {
    std::array<OpcodeMeta, kLabelTableSize> table{};
    for (usize i = 0u; i < kLabelTableSize; ++i) {
        table[i] = OpcodeMeta{.length = ComputeOpcodeLength(static_cast<u8>(i))};
    }
    return table;
}

inline constexpr std::array<OpcodeMeta, kLabelTableSize> kOpcodeTable = BuildOpcodeTable();

struct BytecodeCursor {
    Span<const u8> code{};

    [[nodiscard]] u8 ReadU8(usize pos) const noexcept { return pos < code.size() ? code[pos] : 0u; }
    [[nodiscard]] u16 ReadBeU16(usize pos) const noexcept {
        constexpr u32 kByteShift = 8u;
        return static_cast<u16>((static_cast<u16>(ReadU8(pos)) << kByteShift) | ReadU8(pos + 1u));
    }
};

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
        pc += kOpcodeTable[op].length;
    }
}

Opt<u16> LabelTable::Lookup(Span<const u8> code, u8 label_id) noexcept {
    EnsureBuilt(code);
    if (!usable) return ActorScriptVM::FindLabel(code, label_id);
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
    if (bytecode.size() < 2u) return std::nullopt;
    usize pc = 0u;
    while (pc < bytecode.size()) {
        const u8 op = bytecode[pc];
        if (op == internal::kOpFlowSkipLabel) {
            if (pc + 1u < bytecode.size() && bytecode[pc + 1u] == label_id) {
                return static_cast<u16>(pc + 2u);
            }
            pc += 2u;
            continue;
        }
        pc += internal::kOpcodeTable[op].length;
    }
    return std::nullopt;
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
    if (state.wait_ticks > 0u) {
        --state.wait_ticks;
        out.yielded = true;
        return out;
    }

    internal::LabelTable labels{};
    while (state.pc < bytecode.size() && out.ops_executed < kMaxOpsPerTick) {
        const u8 op = bytecode[state.pc];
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
        const bool cont = ((op & internal::kGroupMask) == internal::kGrpFlow)
                              ? internal::ExecFlowWithLabels(bytecode, op, state, host, out, labels)
                              : DispatchOp(bytecode, op, state, host, out);
        if (!cont) break;
    }

    if (state.pc >= bytecode.size()) {
        state.ended = true;
        out.ended = true;
    }
    return out;
}

} // namespace bof3::script
