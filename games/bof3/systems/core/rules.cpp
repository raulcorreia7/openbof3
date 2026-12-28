#include <bof3/systems/core/flag_bits.hpp>
#include <bof3/systems/core/frame_dispatch.hpp>
#include <bof3/systems/core/runtime.hpp>
#include <bof3/systems/core/setup_script.hpp>

namespace bof3::frame {

void RunSceneFrame(const SceneFrameSteps& steps) {
    steps.party_run_frame();
    steps.camera_update();
    steps.area_draw_indicator();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_assign_draw_layers();
    steps.actor_dispatch_all();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

void RunMenuUpdateFrame(const MenuFrameSteps& steps) {
    steps.game_scenario_update();
    steps.menu_dispatch_step();
    steps.ui_panel_update_tasks();
}

void RunFieldFrame(const FieldFrameSteps& steps) {
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.area_scene_draw();
    steps.ui_panel_update_tasks();
    steps.menu_dispatch_screen();
}

void RunTwoStepFrame(const TwoStepFrame& steps) {
    steps.update();
    steps.ui_panel_update_tasks();
}

void RunAreaFrame(const AreaFrameSteps& steps) {
    steps.actor_update_scroll_mode();
    steps.area_step_party_actors();
    steps.party_run_frame();
    steps.actor_run_interactions();
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.gfx_palette_update_animations();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

void RunAreaScenarioFrame(const AreaFrameSteps& steps) {
    steps.game_scenario_update();
    steps.ui_panel_update_tasks();
    RunAreaFrame(steps);
}

void RunAreaLoadingFrame(const AreaFrameSteps& steps) {
    steps.camera_update();
    steps.area_update_party();
    steps.area_queue_party_draw();
    steps.area_queue_actors();
    steps.actor_dispatch_all();
    steps.actor_palette_fades_apply();
    steps.area_scene_draw();
}

} // namespace bof3::frame

namespace bof3::story {
namespace {

constexpr u32 kByteShiftBits = 3u;
constexpr u32 kBitOffsetMask = 7u;
constexpr u32 kByteMask = 0xFFu;
constexpr usize kSetupOpcodeGroupCount = 16u;
constexpr u32 kSetupOpcodeGroupShift = 4u;
constexpr i32 kSetupIfHeaderBytes = 3;
constexpr u32 kMaxSetupScriptSteps = 4096u;
constexpr u32 kMaxSetupRecursionDepth = 32u;

u8* SkipSetupIfBounded(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths, u32& fuel,
                       u32 depth) noexcept;
u8* SkipSetupIfChainBounded(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths, u32& fuel,
                            u32 depth) noexcept;

u8* SkipSetupBranchBounded(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths, u32& fuel,
                           u32 depth) noexcept {
    if (script == nullptr || fuel == 0u || depth >= kMaxSetupRecursionDepth) {
        return script;
    }
    --fuel;
    switch (static_cast<SetupControl>(script[0])) {
    case SetupControl::If:
    case SetupControl::IfNot:
        return SkipSetupIfBounded(script, opcode_lengths, fuel, depth + 1u);
    case SetupControl::IfChain:
        return SkipSetupIfChainBounded(script, opcode_lengths, fuel, depth + 1u);
    case SetupControl::SetScenarioIdByte:
        return script + 2;
    case SetupControl::SetScenarioID:
        return script + 1;
    default:
        return script;
    }
}

u8* SkipSetupIfBounded(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths, u32& fuel,
                       u32 depth) noexcept {
    if (script == nullptr) {
        return nullptr;
    }
    u8* cursor = script + kSetupIfHeaderBytes;
    while (fuel > 0u) {
        --fuel;
        const u8 opcode = *cursor;
        if (opcode == static_cast<u8>(SetupControl::BlockEnd)) {
            return cursor + 1;
        }
        if (opcode == static_cast<u8>(SetupControl::StreamEnd)) {
            return cursor;
        }
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            if (opcode == static_cast<u8>(SetupControl::BlockElse)) {
                ++cursor;
            } else if (opcode < static_cast<u8>(SetupControl::BlockElse)) {
                u8* next = SkipSetupBranchBounded(cursor, opcode_lengths, fuel, depth);
                if (next == cursor) {
                    return cursor;
                }
                cursor = next;
                if (*cursor == static_cast<u8>(SetupControl::BlockElse)) {
                    ++cursor;
                }
            } else {
                return cursor;
            }
        } else {
            const u8 step = opcode_lengths[opcode >> kSetupOpcodeGroupShift];
            if (step == 0u) {
                return cursor;
            }
            cursor += step;
        }
    }
    return cursor;
}

u8* SkipSetupIfChainBounded(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths, u32& fuel,
                            u32 depth) noexcept {
    if (script == nullptr) {
        return nullptr;
    }
    u8* cursor = script + 2;
    while (fuel > 0u) {
        --fuel;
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
            case SetupControl::SetScenarioID: {
                u8* next = SkipSetupBranchBounded(cursor, opcode_lengths, fuel, depth);
                if (next == cursor) {
                    return cursor;
                }
                cursor = next;
                break;
            }
            default:
                return cursor;
            }
        } else {
            const u8 step = opcode_lengths[opcode >> kSetupOpcodeGroupShift];
            if (step == 0u) {
                return cursor;
            }
            cursor += step;
        }
    }
    return cursor;
}

} // namespace

u32 SetFlagBit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & kByteMask;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> kByteShiftBits] =
        static_cast<u8>(bytes[masked >> kByteShiftBits] | static_cast<u8>(1u << (masked & kBitOffsetMask)));
    return masked;
}

u32 ClearFlagBit(void* bits, u32 bit_index) noexcept {
    const u32 masked = bit_index & kByteMask;
    auto* bytes = static_cast<u8*>(bits);
    bytes[masked >> kByteShiftBits] =
        static_cast<u8>(bytes[masked >> kByteShiftBits] & static_cast<u8>(~(1u << (masked & kBitOffsetMask))));
    return masked;
}

i32 TestFlagBit(const void* bits, i32 bit_index) noexcept {
    const u32 masked = static_cast<u32>(bit_index) & kByteMask;
    const auto* bytes = static_cast<const u8*>(bits);
    return static_cast<i32>((static_cast<u32>(bytes[masked >> kByteShiftBits]) >> (masked & kBitOffsetMask)) & 1u);
}

void ToggleFlagBit(void* bits, u8 bit_index) noexcept {
    auto* bytes = static_cast<u8*>(bits);
    bytes[bit_index >> kByteShiftBits] =
        static_cast<u8>(bytes[bit_index >> kByteShiftBits] ^ static_cast<u8>(1u << (bit_index & kBitOffsetMask)));
}

void CopyBytesForward(u8* dest, const u8* src, i32 count) noexcept {
    for (i32 i = 0; i < count; ++i) {
        dest[i] = src[i];
    }
}

void CopyString(u8* dest, const u8* src, i32 limit) noexcept {
    if (dest == nullptr || src == nullptr || limit <= 0) {
        return;
    }
    const auto max_chars = static_cast<usize>(limit - 1);
    usize index = 0u;
    while (index < max_chars) {
        const u8 byte = src[index];
        if (byte == 0u) {
            break;
        }
        dest[index] = byte;
        ++index;
    }
    dest[index] = 0u;
}

i32 CountCommandGlyphs(const u8* command_stream) noexcept {
    const u8* cursor = command_stream;
    u32 count = 0u;
    u32 index = 0u;
    while (true) {
        const u8 command = *cursor;
        if (command == kStringEnd) {
            break;
        }
        ++count;
        if (command == kStringSkip || command == kStringSkipAlt || command == kStringNum) {
            cursor += 2;
            index += 2u;
        } else {
            cursor += 1;
            index += 1u;
        }
        if ((index & kByteMask) >= kTextNameMaxLength) {
            break;
        }
    }
    return static_cast<i32>(count & kByteMask);
}

u8* SkipSetupBranch(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths) noexcept {
    u32 fuel = kMaxSetupScriptSteps;
    return SkipSetupBranchBounded(script, opcode_lengths, fuel, 0u);
}

u8* SkipSetupIf(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths) noexcept {
    u32 fuel = kMaxSetupScriptSteps;
    return SkipSetupIfBounded(script, opcode_lengths, fuel, 0u);
}

u8* SkipSetupIfChain(u8* script, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths) noexcept {
    u32 fuel = kMaxSetupScriptSteps;
    return SkipSetupIfChainBounded(script, opcode_lengths, fuel, 0u);
}

u8* SkipSetupChainBody(u8* cursor, std::span<const u8, kSetupOpcodeGroupCount> opcode_lengths) noexcept {
    if (cursor == nullptr) {
        return nullptr;
    }
    u32 fuel = kMaxSetupScriptSteps;
    while (fuel > 0u) {
        --fuel;
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID: {
                u8* next = SkipSetupBranchBounded(cursor, opcode_lengths, fuel, 0u);
                if (next == cursor) {
                    return cursor;
                }
                cursor = next;
                break;
            }
            case SetupControl::ChainElseIf:
                return cursor;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                return cursor;
            }
        } else {
            const u8 step = opcode_lengths[opcode >> kSetupOpcodeGroupShift];
            if (step == 0u) {
                return cursor;
            }
            cursor += step;
        }
    }
    return cursor;
}

u8* RunSetupChainBody(u8* cursor, SetupCallback run_branch, SetupCallback run_record) {
    if (cursor == nullptr || run_branch == nullptr || run_record == nullptr) {
        return cursor;
    }
    u32 fuel = kMaxSetupScriptSteps;
    while (fuel > 0u) {
        --fuel;
        const u8 opcode = *cursor;
        if (opcode >= static_cast<u8>(SetupControl::If)) {
            switch (static_cast<SetupControl>(opcode)) {
            case SetupControl::If:
            case SetupControl::IfNot:
            case SetupControl::IfChain:
            case SetupControl::SetScenarioIdByte:
            case SetupControl::SetScenarioID: {
                u8* next = run_branch(cursor);
                if (next == nullptr || next <= cursor) {
                    return cursor;
                }
                cursor = next;
                break;
            }
            case SetupControl::ChainElseIf:
                cursor += 2;
                break;
            case SetupControl::ChainBranchEnd:
                return cursor + 1;
            case SetupControl::ChainElse:
                ++cursor;
                break;
            default:
                return cursor;
            }
        } else {
            u8* next = run_record(cursor);
            if (next == nullptr || next <= cursor) {
                return cursor;
            }
            cursor = next;
        }
    }
    return cursor;
}

void ReturnToStart(Host& h) noexcept {
    h.cursor->sub_step = 0u;
    h.cursor->step = 0;
}

void FinishScriptAndReset(Host& h, bool clear_all_vars) noexcept {
    if (clear_all_vars) {
        h.vars->ClearAll();
    } else {
        h.vars->ClearExceptChoice();
    }
    h.clear_script(h.user);
    ReturnToStart(h);
}

void WaitMessage(Host& h, u32 msg_id, u8 next_step) noexcept {
    h.start_message(h.user, msg_id);
    h.set_game_request(h.user, kRequestMessage);
    h.cursor->sub_step = next_step;
}

void ShowWarningStep(Host& h, u32 msg_id, i8 next_step) noexcept {
    if (h.cursor->sub_step == 0u) {
        h.start_message(h.user, msg_id);
        h.set_game_request(h.user, kRequestMessage);
        h.cursor->sub_step = 1u;
        return;
    }
    if (h.cursor->sub_step == 1u && h.game_request(h.user) != kRequestMessage) {
        h.clear_script(h.user);
        h.cursor->sub_step = 0u;
        h.cursor->step = next_step;
    }
}

} // namespace bof3::story
