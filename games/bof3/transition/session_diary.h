#pragma once

#ifdef __cplusplus
namespace bof3 {
struct DiaryMenu;
}
const bof3::DiaryMenu& session_diary();
extern "C" {
#endif

typedef enum { DIARY_WAIT, DIARY_LEAVE, DIARY_CREATE, DIARY_OVERWRITE, DIARY_FULL } DiaryAction;
typedef enum { DIARY_PENDING, DIARY_TOGGLE, DIARY_CANCEL, DIARY_DECLINE, DIARY_WRITE } DiaryAnswer;

unsigned session_diary_slot(unsigned current, unsigned count, int up, int down);
DiaryAction session_diary_select(int confirm, int cancel, int occupied, int space);
DiaryAnswer session_diary_answer(int yes, int confirm, int cancel, int horizontal);

#ifdef __cplusplus
}
#endif
