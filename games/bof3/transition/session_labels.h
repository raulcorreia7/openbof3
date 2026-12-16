#pragma once
#ifdef __cplusplus
namespace bof3 {
class MenuLabels;
}
const bof3::MenuLabels& session_labels();

extern "C" {
#endif

enum MenuLabelGroup { LABEL_COMMAND, LABEL_INVENTORY, LABEL_ABILITY, LABEL_EQUIPMENT };

unsigned char* session_menu_label(unsigned group, unsigned index, unsigned char* text, unsigned capacity);

#ifdef __cplusplus
}
#endif
