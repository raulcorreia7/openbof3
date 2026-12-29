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
constexpr u8 kFacingMask = 0x07u;
constexpr u8 kSemiTransparentBit = 0x80u;
constexpr u32 kByteShift = 8u;
constexpr f32 kHalfCellOffset = 0.5f;
constexpr usize kScriptVarSlot3 = 3u;
constexpr usize kIfHeaderBytes = 3u;
constexpr usize kPayloadMinScrollRoute = 1u;
constexpr usize kPayloadMinEntityCallback = 3u;
constexpr usize kPayloadMinStagedActor = 6u;
constexpr usize kPayloadMinDefRow = 13u;
constexpr usize kPayloadMinBlocker = 11u;
constexpr usize kPayloadMinSearchSpot = 12u;
constexpr usize kPayloadMinStandard = 15u;
constexpr usize kPayloadMinDirectSprite = 15u;
constexpr usize kPayloadOffPosXHalfStd = 5u;
constexpr usize kPayloadOffPosXIntStd = 6u;
constexpr usize kPayloadOffPosYHalfStd = 7u;
constexpr usize kPayloadOffPosYIntStd = 8u;
constexpr usize kPayloadOffMsgHiStd = 13u;
constexpr usize kPayloadOffMsgLoStd = 14u;
constexpr usize kPayloadOffRouteStd = 15u;
constexpr usize kPayloadOffPosXHalfShort = 3u;
constexpr usize kPayloadOffPosXIntShort = 4u;
constexpr usize kPayloadOffPosYHalfShort = 5u;
constexpr usize kPayloadOffPosYIntShort = 6u;
constexpr usize kPayloadOffSearchFlag = 7u;
constexpr usize kPayloadOffSearchItem = 8u;
constexpr usize kPayloadOffSearchCat = 9u;
constexpr usize kPayloadOffSearchParam = 11u;
constexpr usize kPayloadOffDefPosXHalf = 0u;
constexpr usize kPayloadOffDefPosXInt = 1u;
constexpr usize kPayloadOffDefPosYHalf = 2u;
constexpr usize kPayloadOffDefPosYInt = 3u;
constexpr usize kPayloadOffDefModel = 8u;
constexpr usize kPayloadOffDefTalkHi = 11u;
constexpr usize kPayloadOffDefTalkLo = 12u;
constexpr usize kPayloadOffDirectTalkHi = 11u;
constexpr usize kPayloadOffDirectTalkLo = 12u;
constexpr usize kPayloadOffStagedXHalf = 1u;
constexpr usize kPayloadOffStagedXInt = 2u;
constexpr usize kPayloadOffStagedYHalf = 3u;
constexpr usize kPayloadOffStagedYInt = 4u;
constexpr usize kPayloadOffStagedLink = 5u;

[[nodiscard]] u8 PayloadByte(const SetupRecord& rec, usize idx) noexcept {
    return idx < rec.payload.size() ? rec.payload[idx] : 0u;
}

[[nodiscard]] u16 PayloadBeU16(const SetupRecord& rec, usize hi_idx, usize lo_idx) noexcept {
    return static_cast<u16>((static_cast<u16>(PayloadByte(rec, hi_idx)) << kByteShift) | PayloadByte(rec, lo_idx));
}

[[nodiscard]] Vec2 DecodeHalfPair(const SetupRecord& rec, usize x_half_idx, usize x_int_idx, usize y_half_idx,
                                  usize y_int_idx) noexcept {
    const f32 px =
        static_cast<f32>(PayloadByte(rec, x_int_idx)) + (PayloadByte(rec, x_half_idx) != 0u ? kHalfCellOffset : 0.0f);
    const f32 py =
        static_cast<f32>(PayloadByte(rec, y_int_idx)) + (PayloadByte(rec, y_half_idx) != 0u ? kHalfCellOffset : 0.0f);
    return Vec2{px, py};
}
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

void SyncFoundGenesMaskToSetupState(u32 found_genes_mask, SetupStreamState& state) noexcept {
    state.genes_found.fill(false);
    const u32 masked = found_genes_mask & kRetailDragonGeneMask;
    for (usize i = 0u; i < kRetailDragonGeneCount; ++i) {
        state.genes_found[i] = ((masked & (1u << i)) != 0u);
    }
}

u32 ExtractFoundGenesMaskFromSetupState(const SetupStreamState& state) noexcept {
    u32 mask = 0u;
    for (usize i = 0u; i < kRetailDragonGeneCount; ++i) {
        if (state.genes_found[i]) mask |= (1u << i);
    }
    return mask;
}

SetupStreamVM::SetupStreamVM() noexcept = default;

DecodedSetupRecord SetupStreamVM::DecodeRecord(const SetupRecord& record) noexcept {
    DecodedSetupRecord out{};
    out.raw_opcode = record.opcode;
    out.direction = record.opcode & kFacingMask;
    const u8 family = static_cast<u8>(record.opcode >> kOpcodeGroupShift);
    if (family > static_cast<u8>(SetupRecordKind::StagedActor)) {
        return out;
    }
    out.kind = static_cast<SetupRecordKind>(family);
    switch (out.kind) {
    case SetupRecordKind::ScrollRoute:
        if (record.payload.size() < kPayloadMinScrollRoute) return out;
        out.route_id = PayloadByte(record, 0u);
        out.valid = true;
        return out;
    case SetupRecordKind::EntityCallback:
        if (record.payload.size() < kPayloadMinEntityCallback) return out;
        if (PayloadByte(record, 0u) != 0u) {
            out.callback_index = PayloadByte(record, 2u);
            out.sets_callback = true;
        } else {
            out.message_id = PayloadBeU16(record, 1u, 2u);
            out.sets_message_id = true;
        }
        out.valid = true;
        return out;
    case SetupRecordKind::StagedActor:
        if (record.payload.size() < kPayloadMinStagedActor) return out;
        out.actor_type = PayloadByte(record, 0u);
        out.position = DecodeHalfPair(record, kPayloadOffStagedXHalf, kPayloadOffStagedXInt, kPayloadOffStagedYHalf,
                                      kPayloadOffStagedYInt);
        out.link_slot = PayloadByte(record, kPayloadOffStagedLink);
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::EntityBlocker:
        if (record.payload.size() < kPayloadMinBlocker) return out;
        out.scene_record_id = PayloadBeU16(record, 0u, 1u);
        out.semi_transparent = (PayloadByte(record, 2u) & kSemiTransparentBit) != 0u;
        out.position = DecodeHalfPair(record, kPayloadOffPosXHalfShort, kPayloadOffPosXIntShort,
                                      kPayloadOffPosYHalfShort, kPayloadOffPosYIntShort);
        out.blocks_walk = true;
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::EntitySearchSpot:
        if (record.payload.size() < kPayloadMinSearchSpot) return out;
        out.scene_record_id = PayloadBeU16(record, 0u, 1u);
        out.semi_transparent = (PayloadByte(record, 2u) & kSemiTransparentBit) != 0u;
        out.position = DecodeHalfPair(record, kPayloadOffPosXHalfShort, kPayloadOffPosXIntShort,
                                      kPayloadOffPosYHalfShort, kPayloadOffPosYIntShort);
        out.search_flag_bit = PayloadByte(record, kPayloadOffSearchFlag);
        out.reward_item_id = PayloadByte(record, kPayloadOffSearchItem);
        out.reward_category = PayloadByte(record, kPayloadOffSearchCat);
        out.search_param = PayloadByte(record, kPayloadOffSearchParam);
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::EntityDefRow:
    case SetupRecordKind::PartyDefRow:
        if (record.payload.size() < kPayloadMinDefRow) return out;
        out.position = DecodeHalfPair(record, kPayloadOffDefPosXHalf, kPayloadOffDefPosXInt, kPayloadOffDefPosYHalf,
                                      kPayloadOffDefPosYInt);
        out.scene_record_id = PayloadByte(record, kPayloadOffDefModel);
        out.message_id = PayloadBeU16(record, kPayloadOffDefTalkHi, kPayloadOffDefTalkLo);
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::EntityNoSceneRecord:
        if (record.payload.size() < kPayloadMinDirectSprite) return out;
        out.actor_type = PayloadByte(record, 0u);
        out.position = DecodeHalfPair(record, kPayloadOffPosXHalfShort, kPayloadOffPosXIntShort,
                                      kPayloadOffPosYHalfShort, kPayloadOffPosYIntShort);
        out.message_id = PayloadBeU16(record, kPayloadOffDirectTalkHi, kPayloadOffDirectTalkLo);
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::Entity:
    case SetupRecordKind::EntityNoRoute:
    case SetupRecordKind::EntityAttached:
    case SetupRecordKind::EntityVoiced:
    case SetupRecordKind::EntityWithAction:
    case SetupRecordKind::EntityAttachedFixedFlags:
    case SetupRecordKind::EntityBattleEntry:
        if (record.payload.size() < kPayloadMinStandard) return out;
        out.scene_record_id = PayloadBeU16(record, 0u, 1u);
        out.semi_transparent = (PayloadByte(record, 2u) & kSemiTransparentBit) != 0u;
        if (out.kind == SetupRecordKind::EntityAttachedFixedFlags || out.kind == SetupRecordKind::EntityBattleEntry) {
            out.position = DecodeHalfPair(record, 4u, 5u, 6u, 7u);
        } else {
            out.position = DecodeHalfPair(record, kPayloadOffPosXHalfStd, kPayloadOffPosXIntStd, kPayloadOffPosYHalfStd,
                                          kPayloadOffPosYIntStd);
        }
        out.message_id = PayloadBeU16(record, kPayloadOffMsgHiStd, kPayloadOffMsgLoStd);
        if (record.payload.size() > kPayloadOffRouteStd) {
            out.route_id = PayloadByte(record, kPayloadOffRouteStd);
        }
        out.has_position = true;
        out.valid = true;
        return out;
    case SetupRecordKind::Unknown:
        return out;
    }
    return out;
}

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
    const DecodedSetupRecord decoded = DecodeRecord(rec);
    if (decoded.valid) {
        out.decoded.push_back(decoded);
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
