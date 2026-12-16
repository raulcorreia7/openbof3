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

typedef enum { DIARY_ERROR, DIARY_ASK_FORMAT, DIARY_NEW_LIST, DIARY_FINISH, DIARY_LIST_FULL } DiaryPanel;
typedef struct {
    DiaryPanel panel;
    unsigned char message, resume;
} DiaryReport;
DiaryReport session_diary_report(int status);

unsigned session_diary_slot(unsigned current, unsigned count, int up, int down);
DiaryAction session_diary_select(int confirm, int cancel, int occupied, int space);
DiaryAnswer session_diary_answer(int yes, int confirm, int cancel, int horizontal);

typedef enum { DIARY_CHECKED, DIARY_PREPARED, DIARY_BUILT, DIARY_STORED } DiaryStage;
typedef enum { DIARY_STOP, DIARY_PREPARE, DIARY_BUILD, DIARY_STORE, DIARY_DONE, DIARY_FAILED } DiaryTask;
typedef struct {
    DiaryTask next;
    int consume_block, write_error;
    unsigned notice_ticks;
} DiaryPlan;
DiaryPlan session_diary_write(DiaryStage stage, int create, int success, int error, int space);

#ifdef __cplusplus
}
#endif
