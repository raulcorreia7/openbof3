#pragma once

#include <bof3/assets/schema/types.hpp>

#include <span>

namespace bof3::story {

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

// Steps over one area setup control record without running it.
u8* SkipSetupBranch(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;

// Steps over a 0xF0 or 0xF1 area setup block up to and including its 0xFE end opcode.
u8* SkipSetupIf(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;

// Steps over a 0xF4 area setup if-chain up to and including its 0xF5 end opcode.
u8* SkipSetupIfChain(u8* script, std::span<const u8, 16> opcode_lengths) noexcept;

// Steps over one if-chain branch up to its 0xF8 end opcode, or stops at the next 0xF6 else-if.
u8* SkipSetupChainBody(u8* cursor, std::span<const u8, 16> opcode_lengths) noexcept;

// Runs the records of one if-chain branch up to and including its 0xF8 end opcode.
u8* RunSetupChainBody(u8* cursor, SetupCallback run_branch, SetupCallback run_record);

} // namespace bof3::story
