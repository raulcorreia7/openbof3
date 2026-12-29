#include <bof3/systems/script/setup_stream_vm.hpp>

#include <algorithm>

namespace bof3::script {
namespace {

constexpr u8 kControlIf = static_cast<u8>(story::SetupControl::If);
constexpr u8 kControlIfNot = static_cast<u8>(story::SetupControl::IfNot);
constexpr u8 kControlIfChain = static_cast<u8>(story::SetupControl::IfChain);
constexpr u8 kControlChainEnd = static_cast<u8>(story::SetupControl::ChainEnd);
constexpr u8 kControlChainElseIf = static_cast<u8>(story::SetupControl::ChainElseIf);
constexpr u8 kControlChainElse = static_cast<u8>(story::SetupControl::ChainElse);
constexpr u8 kControlChainBranchEnd = static_cast<u8>(story::SetupControl::ChainBranchEnd);
constexpr u8 kControlSetScenarioIdByte = static_cast<u8>(story::SetupControl::SetScenarioIdByte);
constexpr u8 kControlSetScenarioId = static_cast<u8>(story::SetupControl::SetScenarioID);
constexpr u8 kControlBlockElse = static_cast<u8>(story::SetupControl::BlockElse);
constexpr u8 kControlBlockEnd = static_cast<u8>(story::SetupControl::BlockEnd);
constexpr u8 kControlStreamEnd = static_cast<u8>(story::SetupControl::StreamEnd);
constexpr u8 kTestIndexMask = 0x1Fu;
constexpr u8 kOpcodeGroupMask = 0xF0u;
constexpr u8 kVarTestOpcodeGroup = 0xA0u;
constexpr u8 kVarIndexShift = 2u;
constexpr u8 kVarIndexMask = 0x03u;
constexpr u32 kOpcodeGroupShift = 4u;
constexpr u8 kDefaultRecordLength = 4u;
constexpr usize kScriptVarSlot3 = 3u;
constexpr usize kIfHeaderBytes = 3u;
constexpr std::array<u8, kSetupOpcodeGroupCount> kAreaRecordLengths{{
    17u,
    16u,
    19u,
    18u,
    17u,
    18u,
    16u,
    17u,
    12u,
    13u,
    14u,
    14u,
    2u,
    4u,
    7u,
    1u,
}};

[[nodiscard]] bool MapTest(const std::array<bool, kSetupFlagTableSize>& table, u32 key) noexcept {
    return key < table.size() && table[key];
}

// Setup streams from the area importer carry variable-size records. Compact
// authored lists use four-byte records and may contain control bytes in their payloads.
[[nodiscard]] constexpr u8 AreaRecordLength(usize group) noexcept {
    return group < kAreaRecordLengths.size() ? kAreaRecordLengths[group] : 1u;
}

[[nodiscard]] bool IsAreaStream(Span<const u8> stream) noexcept {
    for (usize pc = 0u; pc < stream.size();) {
        const u8 op = stream[pc];
        if (op == kControlStreamEnd) return pc + 1u == stream.size();
        if (op < kControlIf)
            pc += AreaRecordLength(op >> kOpcodeGroupShift);
        else if (op == kControlIf || op == kControlIfNot)
            pc += kIfHeaderBytes;
        else if (op == kControlIfChain || op == kControlChainElseIf || op == kControlSetScenarioIdByte)
            pc += 2u;
        else
            ++pc;
    }
    return false;
}

[[nodiscard]] bool EvaluateExtendedTest(SetupTestId test_id, u8 arg, SetupStreamState& state) noexcept {
    switch (test_id) {
    case SetupTestId::ReservedSlot10:
    case SetupTestId::TestNever:
        return false;
    case SetupTestId::IsLeaderEqual:
        return state.leader_id == arg;
    case SetupTestId::TestEventFlag:
        return MapTest(state.event_flags, arg);
    case SetupTestId::HasVitalItem:
        return MapTest(state.vital_items, arg);
    case SetupTestId::IsScenarioAtMost:
        return state.scenario_id <= arg;
    case SetupTestId::HasPartyFlag:
        return MapTest(state.party_flags, arg);
    case SetupTestId::IsGeneFound:
        return MapTest(state.genes_found, arg);
    case SetupTestId::VarSet: {
        const usize slot = (arg >> kVarIndexShift) & kVarIndexMask;
        state.script_vars[slot] = static_cast<u8>(arg & kVarIndexMask);
        return true;
    }
    case SetupTestId::VarIsEqual: {
        const usize slot = (arg >> kVarIndexShift) & kVarIndexMask;
        return state.script_vars[slot] == (arg & kVarIndexMask);
    }
    case SetupTestId::VarInc: {
        const usize slot = (arg >> kVarIndexShift) & kVarIndexMask;
        ++state.script_vars[slot];
        return true;
    }
    default:
        return false;
    }
}

} // namespace

SetupStreamVM::SetupStreamVM() noexcept = default;

bool SetupStreamVM::EvaluateTest(SetupTestId test_id, u8 arg, SetupStreamState& state) noexcept {
    switch (test_id) {
    case SetupTestId::IsScenarioEqual:
        return state.scenario_id == arg;
    case SetupTestId::IsAreaEqual:
        return state.area_id == arg;
    case SetupTestId::TestSceneFlag:
        return MapTest(state.scene_flags, arg);
    case SetupTestId::IsScriptVar0Equal:
        return state.script_vars[0] == arg;
    case SetupTestId::IsScriptVar1Equal:
        return state.script_vars[1] == arg;
    case SetupTestId::IsScriptVar2Equal:
        return state.script_vars[2] == arg;
    case SetupTestId::IsScriptVar3Equal:
        return state.script_vars[kScriptVarSlot3] == arg;
    case SetupTestId::IsScenarioStateEqual:
        return state.scenario_state == arg;
    case SetupTestId::IsCellTypeEqual:
        return state.cell_type == arg;
    case SetupTestId::TestScenarioFlag:
        return state.scenario_flags[1] == (arg == 1u);
    default:
        return EvaluateExtendedTest(test_id, arg, state);
    }
}

bool SetupStreamVM::EvaluateRawTest(u8 test_code, u8 arg, SetupStreamState& state) noexcept {
    // Flow operands encode the register in the opcode and use the entire following byte.
    if ((test_code & kOpcodeGroupMask) == kVarTestOpcodeGroup) {
        auto& value = state.script_vars[(test_code >> kVarIndexShift) & kVarIndexMask];
        switch (test_code & kVarIndexMask) {
        case 0u:
            value = arg;
            return true;
        case 1u:
            return value == arg;
        case 2u:
            ++value;
            return true;
        default:
            return false;
        }
    }
    const u8 idx = test_code & kTestIndexMask;
    if (idx >= kTotalSetupTests) {
        return false;
    }
    return EvaluateTest(static_cast<SetupTestId>(idx), arg, state);
}

usize SetupStreamVM::SkipRecord(Span<const u8> stream, usize pc) const noexcept {
    if (pc >= stream.size()) {
        return stream.size();
    }
    const u8 op = stream[pc];
    const u8 len = m_opcode_lengths[op >> kOpcodeGroupShift];
    return std::min(stream.size(), pc + std::max<u8>(len, 1u));
}

usize SetupStreamVM::EmitRecord(Span<const u8> stream, usize pc, SetupStreamState& state,
                                SetupStreamResult& out) const {
    if (pc >= stream.size()) {
        return stream.size();
    }
    const u8 op = stream[pc];
    const usize next = SkipRecord(stream, pc);
    if (next - pc < m_opcode_lengths[op >> kOpcodeGroupShift]) return stream.size();
    SetupRecord rec{};
    rec.opcode = op;
    if (next > pc + 1u) {
        rec.payload.assign(stream.begin() + static_cast<isize>(pc + 1u), stream.begin() + static_cast<isize>(next));
    }
    ++out.records_executed;
    if (m_hooks.on_record != nullptr && m_hooks.on_record(m_hooks.userdata, rec, state) == SetupHookDecision::Handled) {
        return next;
    }
    out.records.push_back(std::move(rec));
    return next;
}

namespace {

[[nodiscard]] bool IsNestedBranchOp(u8 op) noexcept {
    return op == kControlIf || op == kControlIfNot || op == kControlIfChain;
}

} // namespace

usize SetupStreamVM::SkipIfBody(Span<const u8> stream, usize pc) const noexcept {
    usize cursor = std::min(stream.size(), pc + kIfHeaderBytes);
    while (cursor < stream.size()) {
        const u8 cur = stream[cursor];
        if (IsNestedBranchOp(cur)) {
            cursor = SkipBranch(stream, cursor);
        } else if (cur == kControlBlockEnd) {
            return cursor + 1u;
        } else if (cur == kControlBlockElse || cur == kControlSetScenarioId) {
            ++cursor;
        } else if (cur == kControlSetScenarioIdByte) {
            cursor = std::min(stream.size(), cursor + 2u);
        } else if (cur == kControlStreamEnd) {
            return cursor;
        } else {
            cursor = SkipRecord(stream, cursor);
        }
    }
    return cursor;
}

usize SetupStreamVM::SkipChainBody(Span<const u8> stream, usize pc) const noexcept {
    usize cursor = std::min(stream.size(), pc + 2u);
    while (cursor < stream.size()) {
        const u8 cur = stream[cursor];
        if (cur == kControlChainEnd) return cursor + 1u;
        if (cur == kControlChainElseIf || cur == kControlSetScenarioIdByte) {
            cursor = std::min(stream.size(), cursor + 2u);
        } else if (cur == kControlChainElse || cur == kControlChainBranchEnd || cur == kControlSetScenarioId) {
            ++cursor;
        } else if (IsNestedBranchOp(cur)) {
            cursor = SkipBranch(stream, cursor);
        } else if (cur == kControlStreamEnd) {
            return cursor;
        } else {
            cursor = SkipRecord(stream, cursor);
        }
    }
    return cursor;
}

usize SetupStreamVM::SkipBranch(Span<const u8> stream, usize pc) const noexcept {
    if (pc >= stream.size()) return stream.size();
    const u8 op = stream[pc];
    if (op == kControlIf || op == kControlIfNot) return SkipIfBody(stream, pc);
    if (op == kControlIfChain) return SkipChainBody(stream, pc);
    return std::min(stream.size(), pc + (op == kControlSetScenarioIdByte ? 2u : 1u));
}

usize SetupStreamVM::RunIfBlock(Span<const u8> stream, usize pc, bool negate, SetupStreamState& state,
                                SetupStreamResult& out) const {
    if (pc + 2u >= stream.size()) {
        return stream.size();
    }
    const u8 test_code = stream[pc + 1u];
    const u8 arg = stream[pc + 2u];
    const bool raw_cond = EvaluateRawTest(test_code, arg, state);
    if (m_hooks.on_branch != nullptr) {
        m_hooks.on_branch(m_hooks.userdata, test_code, arg, raw_cond, state);
    }
    const bool cond = raw_cond != negate;
    ++out.branches_evaluated;

    usize cursor = pc + kIfHeaderBytes;
    bool in_else = false;
    while (cursor < stream.size()) {
        const u8 cur = stream[cursor];
        if (cur == kControlBlockEnd) {
            return cursor + 1u;
        }
        if (cur == kControlBlockElse) {
            in_else = true;
            ++cursor;
            continue;
        }
        if (cur == kControlStreamEnd) {
            return cursor;
        }
        const bool active = cond ? !in_else : in_else;
        if (cur >= kControlIf) {
            cursor = active ? RunBranch(stream, cursor, state, out) : SkipBranch(stream, cursor);
        } else {
            cursor = active ? EmitRecord(stream, cursor, state, out) : SkipRecord(stream, cursor);
        }
    }
    return cursor;
}

usize SetupStreamVM::RunIfChain(Span<const u8> stream, usize pc, SetupStreamState& state,
                                SetupStreamResult& out) const {
    if (pc + 1u >= stream.size()) {
        return stream.size();
    }
    const u8 test_code = stream[pc + 1u];
    ++out.branches_evaluated;

    usize cursor = pc + 2u;
    bool matched = false;
    bool running_branch = false;
    while (cursor < stream.size()) {
        const u8 cur = stream[cursor];
        if (cur == kControlChainEnd) {
            return cursor + 1u;
        }
        if (cur == kControlChainElseIf) {
            if (cursor + 1u >= stream.size()) {
                return stream.size();
            }
            const u8 arg = stream[cursor + 1u];
            cursor += 2u;
            if (!matched) {
                const bool raw_cond = EvaluateRawTest(test_code, arg, state);
                if (m_hooks.on_branch != nullptr) {
                    m_hooks.on_branch(m_hooks.userdata, test_code, arg, raw_cond, state);
                }
                if (raw_cond) {
                    matched = true;
                    running_branch = true;
                } else {
                    running_branch = false;
                }
            } else {
                running_branch = false;
            }
            continue;
        }
        if (cur == kControlChainElse) {
            ++cursor;
            running_branch = !matched;
            matched = true;
            continue;
        }
        if (cur == kControlChainBranchEnd) {
            ++cursor;
            running_branch = false;
            continue;
        }
        if (cur == kControlStreamEnd) {
            return cursor;
        }
        if (cur >= kControlIf) {
            cursor = running_branch ? RunBranch(stream, cursor, state, out) : SkipBranch(stream, cursor);
        } else {
            cursor = running_branch ? EmitRecord(stream, cursor, state, out) : SkipRecord(stream, cursor);
        }
    }
    return cursor;
}

usize SetupStreamVM::RunBranch(Span<const u8> stream, usize pc, SetupStreamState& state, SetupStreamResult& out) const {
    if (pc >= stream.size()) {
        return stream.size();
    }
    const u8 op = stream[pc];
    switch (op) {
    case kControlIf:
        return RunIfBlock(stream, pc, false, state, out);
    case kControlIfNot:
        return RunIfBlock(stream, pc, true, state, out);
    case kControlIfChain:
        return RunIfChain(stream, pc, state, out);
    case kControlSetScenarioIdByte:
    case kControlSetScenarioId: {
        const bool immediate = op == kControlSetScenarioIdByte;
        if (immediate && pc + 1u >= stream.size()) return stream.size();
        const u8 old_id = state.scenario_id;
        state.scenario_id = immediate ? stream[pc + 1u] : out.final_scenario_id;
        if (old_id != state.scenario_id && m_hooks.on_scenario_change != nullptr)
            m_hooks.on_scenario_change(m_hooks.userdata, old_id, state.scenario_id, state);
        return pc + (immediate ? 2u : 1u);
    }
    default:
        return pc + 1u;
    }
}

SetupStreamResult SetupStreamVM::Execute(Span<const u8> stream, SetupStreamState& state) const {
    if (std::ranges::all_of(m_opcode_lengths, [](u8 length) { return length == 0u; })) {
        auto decoder = *this;
        const bool area_records = IsAreaStream(stream);
        for (usize group = 0; group < kSetupOpcodeGroupCount; ++group)
            decoder.m_opcode_lengths[group] = area_records ? AreaRecordLength(group) : kDefaultRecordLength;
        return decoder.Execute(stream, state);
    }
    // FA restores the scenario selected when this stream began, including inside nested chains.
    SetupStreamResult result{.final_scenario_id = state.scenario_id};
    usize pc = 0u;
    while (pc < stream.size()) {
        const u8 op = stream[pc];
        if (op == kControlStreamEnd) {
            break;
        }
        if (op < kControlIf) {
            pc = EmitRecord(stream, pc, state, result);
        } else {
            pc = RunBranch(stream, pc, state, result);
        }
    }
    result.final_scenario_id = state.scenario_id;
    return result;
}

} // namespace bof3::script
