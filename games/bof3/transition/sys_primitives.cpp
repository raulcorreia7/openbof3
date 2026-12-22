#include <bof3/domain/sys/flag_bits.hpp>
#include <bof3/domain/sys/gte_math.hpp>
#include <bof3/domain/sys/setup_script.hpp>

#include <span>

extern "C" {

int Port_HookEvent(int id, ...);
extern bof3::u8 s_ScriptOpcodeLengths[16];
bof3::u8* Area_RunSetupBranch(bof3::u8* cursor);
bof3::u8* Area_RunSetupRecord(bof3::u8* cursor);

void SYS_SetFlag(void* bits, bof3::u32 bit_index) {
    const bof3::u32 masked = bof3::sys::set_flag_bit(bits, bit_index);
    (void)Port_HookEvent(bof3::sys::kFlagSetHook, bits, masked);
}

void SYS_ClearFlag(void* bits, bof3::u32 bit_index) {
    const bof3::u32 masked = bof3::sys::clear_flag_bit(bits, bit_index);
    (void)Port_HookEvent(bof3::sys::kFlagClearHook, bits, masked);
}

bof3::i32 SYS_TestFlag(void* bits, bof3::i32 bit_index) {
    return bof3::sys::test_flag_bit(bits, bit_index);
}

void SYS_ToggleFlag(void* bits, bof3::u8 bit_index) {
    bof3::sys::toggle_flag_bit(bits, bit_index);
    (void)Port_HookEvent(bof3::sys::kFlagToggleHook, bits, bit_index);
}

void SYS_CopyBytes(bof3::u8* dest_base, bof3::u8* src_base, bof3::i32 count) {
    bof3::sys::copy_bytes_forward(dest_base, src_base, count);
}

void SYS_CopyString(bof3::u8* dest, bof3::u8* src, bof3::i32 limit) {
    bof3::sys::copy_string(dest, src, limit);
}

void MATH_SwapVectors(bof3::sys::PanelSortItem* a, bof3::sys::PanelSortItem* b) {
    bof3::sys::swap_panel_sort_items(*a, *b);
}

void MATH_SetIdentity(bof3::sys::Matrix* matrix) {
    bof3::sys::set_identity(*matrix);
}

bof3::i32 MATH_TriangleWinding(bof3::sys::Pos2* origin, bof3::sys::Pos2* first_point, bof3::sys::Pos2* second_point) {
    return bof3::sys::triangle_winding(*origin, *first_point, *second_point);
}

void EMI_DoNothing(void) {}

void UI_MessageChoiceIdle(void) {}

bof3::i32 Game_ReadCommand(bof3::u8* command_stream) {
    return bof3::sys::count_command_glyphs(command_stream);
}

bof3::u8* Area_SkipSetupBranch(bof3::u8* script) {
    return bof3::sys::skip_setup_branch(script, std::span<const bof3::u8, 16>{s_ScriptOpcodeLengths});
}

bof3::u8* Area_SkipSetupIf(bof3::u8* script) {
    return bof3::sys::skip_setup_if(script, std::span<const bof3::u8, 16>{s_ScriptOpcodeLengths});
}

bof3::u8* Area_SkipSetupIfChain(bof3::u8* script) {
    return bof3::sys::skip_setup_if_chain(script, std::span<const bof3::u8, 16>{s_ScriptOpcodeLengths});
}

bof3::u8* Area_SkipSetupChainBody(bof3::u8* cursor) {
    return bof3::sys::skip_setup_chain_body(cursor, std::span<const bof3::u8, 16>{s_ScriptOpcodeLengths});
}

bof3::u8* Area_RunSetupChainBody(bof3::u8* cursor) {
    return bof3::sys::run_setup_chain_body(cursor, &Area_RunSetupBranch, &Area_RunSetupRecord);
}

} // extern "C"
