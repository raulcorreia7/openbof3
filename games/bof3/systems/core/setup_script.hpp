#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3::domain::scenario {

// Control opcodes for the area setup script stream.
enum class SetupControl : u8 {
    If = 0xF0u,
    IfNot = 0xF1u,
    IfChain = 0xF4u,
    ChainEnd = 0xF5u,
    ChainElseIf = 0xF6u,
    ChainElse = 0xF7u,
    ChainBranchEnd = 0xF8u,
    SetScenarioIdByte = 0xF9u,
    SetScenarioID = 0xFAu,
    BlockElse = 0xFDu,
    BlockEnd = 0xFEu,
    StreamEnd = 0xFFu,
};

using SetupCallback = u8* (*)(u8*);

inline u8* SkipSetupIf(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;
inline u8* SkipSetupIfChain(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;

// Steps over one area setup control record without running it.
inline u8* SkipSetupBranch(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    switch (static_cast<SetupControl>(script[0])) {
    case SetupControl::If:
    case SetupControl::IfNot:
        return SkipSetupIf(script, opcode_lengths);
    case SetupControl::IfChain:
        return SkipSetupIfChain(script, opcode_lengths);
    case SetupControl::SetScenarioIdByte:
        return script + 2;
    case SetupControl::SetScenarioID:
        return script + 1;
    default:
        return script;
    }
}

// Steps over a 0xF0 or 0xF1 area setup block up to and including its 0xFE end opcode.
inline u8* SkipSetupIf(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    u8* cursor = script + 3;
    u8 opcode = *cursor;
    while (opcode != static_cast<u8>(SetupControl::BlockEnd)) {
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            if (opcode < static_cast<u8>(SetupControl::BlockElse)) {
                cursor = SkipSetupBranch(cursor, opcode_lengths);
            }
            if (*cursor == static_cast<u8>(SetupControl::BlockElse)) {
                ++cursor;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
        opcode = *cursor;
    }
    return cursor + 1;
}

// Steps over a 0xF4 area setup if-chain up to and including its 0xF5 end opcode.
inline u8* SkipSetupIfChain(u8* script, std::span<const u8, 16> opcode_lengths) noexcept {
    u8* cursor = script + 2;
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::ChainEnd:
                return cursor + 1;
            case SetupControl::ChainElseIf:
                cursor += 2;
                break;
            case SetupControl::ChainElse:
            case SetupControl::ChainBranchEnd:
                ++cursor;
                break;
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = SkipSetupBranch(cursor, opcode_lengths);
                break;
            default:
                break;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
    }
}

// Steps over one if-chain branch up to its 0xF8 end opcode, or stops at the next 0xF6 else-if.
inline u8* SkipSetupChainBody(u8* cursor, std::span<const u8, 16> opcode_lengths) noexcept {
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = SkipSetupBranch(cursor, opcode_lengths);
                break;
            case SetupControl::ChainElseIf:
                return cursor;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                break;
            }
        } else {
            cursor += opcode_lengths[opcode >> 4u];
        }
    }
}

// Runs the records of one if-chain branch up to and including its 0xF8 end opcode.
inline u8* RunSetupChainBody(u8* cursor, SetupCallback run_branch, SetupCallback run_record) {
    while (true) {
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID:
                cursor = run_branch(cursor);
                break;
            case SetupControl::ChainElseIf:
                cursor += 2;
                break;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                break;
            }
        } else {
            cursor = run_record(cursor);
        }
    }
}

} // namespace bof3::domain::scenario
