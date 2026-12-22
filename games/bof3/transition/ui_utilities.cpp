#include <bof3/ui_utilities.hpp>

#include <span>

extern "C" {

void* psx_host_ptr(bof3::u32 address);
void* Port_HookTableBase(const char* name, const volatile void* default_base);
int Port_HookEvent(int id, ...);

extern bof3::u8 g_UITextFormatBuffer[];
extern bof3::u8 g_TextVariables[];
// GameAreaState.area_id is u16 at offset 0x00 (verified in include/game/game.h and objdump -dr).
extern bof3::u16 g_GameArea;

void UI_TextClearFormatBuffer(void) {
    bof3::ui::clear_format_buffer(std::span<bof3::u8, bof3::ui::kTextFormatBufferBytes>{
        g_UITextFormatBuffer, bof3::ui::kTextFormatBufferBytes});
}

void UI_MessageSetVariable(bof3::u8 slot, bof3::u8 length, const bof3::u8* text) {
    bof3::ui::set_message_variable(g_TextVariables, slot, length, text);
}

bof3::u8* UI_MessageGetText(bof3::u32 resource_id) {
    auto* base = static_cast<bof3::u8*>(
        Port_HookTableBase("shared_messages", psx_host_ptr(bof3::ui::kResourceTableBase)));
    const bof3::ui::SharedMessageEntry entry = bof3::ui::resolve_shared_message(base, resource_id);
    (void)Port_HookEvent(bof3::ui::kHookTextGet, entry.text, bof3::ui::kHookTextShared, entry.group, entry.index,
                         static_cast<unsigned>(g_GameArea));
    return entry.text;
}

bof3::i32 UI_ScrollList(bof3::u8* first_row, bof3::u8* scroll_y, bof3::u8* extra_rows, bof3::u8* scroll) {
    return bof3::ui::step_scroll_list(*first_row, *scroll_y, *extra_rows, *scroll);
}

} // extern "C"
