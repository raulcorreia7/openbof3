#include <bof3/domain/commu/casino_bet.hpp>
#include <bof3/domain/menu/ability_use.hpp>

namespace {

using bof3::domain::StepCallback;
using namespace bof3::domain;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::usize kPadPressedOffset = 0x04u;
constexpr bof3::usize kSaveZennyOffset = 0x678u;

struct FairyGift {
    bof3::u16 threshold;
    bof3::u8 item;
    bof3::u8 category;
};

struct FairyRewardRoll {
    bof3::u8 chance;
    bof3::u8 weights[3];
};

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 mask);
void SND_SEPlay(bof3::u32 se_id);
void FairyCasino_DrawZennyWindow(bof3::i32 x, bof3::i32 y);
void FairyCasino_DrawValueWindow(bof3::i32 x, bof3::i32 y, bof3::u32 digits);
void FairyCasino_DrawCellUnderline(bof3::i32 x, bof3::i32 y);

void Shisu_Begin(void);
void Menu_UpdateShisuStep1(void);
void Menu_UpdateShisuStep2(void);
void Menu_UpdateShisuStep3(void);
void Shisu_End(void);
void Shisu_FadeInStart(void);
void Shisu_FadeInWait(void);
void Shisu_FadeOutStart(void);
void Shisu_FadeOutWait(void);
void Shisu_RunCommandMenu(void);
void Shisu_RunIngredientMenu(void);
void Menu_RunShisuStep2Sub2(void);
void Menu_SetState(void);
void Shisu_WaitModelsReady(void);
void Shisu_StartColorFade(void);
void Shisu_FadeColorsUp(void);
void Shisu_StepColorFade(void);
void Menu_DoNothing__emi_etc_shisu_00(void);
void Shisu_TurnBaseRight(void);
void Shisu_TurnBaseStep(void);
void Shisu_DropBase(void);
void Shisu_BaseHold(void);
void Shisu_ToppingIdle(void);
void Shisu_TurnToppingLeft(void);
void Shisu_TurnToppingStep(void);
void Shisu_ToppingFall(void);
void Shisu_ToppingHold(void);
void Shisu_TurnToppingRight(void);
void UI_CursorDrawPanel(void);
void Menu_UpdateShisuTask1(void);
void Shisu_UpdateCommandPanel(void);
void Menu_UpdateShisuTask3(void);
void Shisu_TaskPanelIdle(void);
void Shisu_Task1PanelSlideOut(void);
void Shisu_Task1PanelSlideIn(void);
void Shisu_Task2PanelSlideOut(void);
void Menu_AdvancePanelY__emi_etc_shisu_00(void);
void Shisu_Task3PanelSlideOut(void);
void Shisu_Task3PanelSetPosX(void);

extern bof3::u8 g_SaveData[];
extern bof3::u8 g_PadStates[];
extern bof3::u16 g_InputMasks[];
extern bof3::i32 g_CasinoStake;
extern bof3::u8 g_Commu02Selection;
extern bof3::u8 g_Commu02Tick;
extern bof3::u8 g_CommuStep__emi_etc_commu00_00;
extern bof3::u8 g_CommuSubStep__emi_etc_commu00_00;
extern bof3::u8 g_CommuSubSubStep__emi_etc_commu00_00;
} // extern "C"

bof3::u8* get_scratch() noexcept {
    return static_cast<bof3::u8*>(psx_host_ptr(kScratchpadBaseAddr));
}

bof3::u16 pad_pressed() noexcept {
    return read_at<bof3::u16>(g_PadStates, kPadPressedOffset);
}

} // namespace

extern "C" {

extern const StepCallback g_ShisuStepHandlers[5] = {
    &Shisu_Begin, &Menu_UpdateShisuStep1, &Menu_UpdateShisuStep2, &Menu_UpdateShisuStep3, &Shisu_End,
};
extern const StepCallback g_ShisuStep1SubStepHandlers[2] = {&Shisu_FadeInStart, &Shisu_FadeInWait};
extern const StepCallback g_ShisuStep3SubStepHandlers[2] = {&Shisu_FadeOutStart, &Shisu_FadeOutWait};
extern const StepCallback g_ShisuStep2SubStepHandlers[3] = {
    &Shisu_RunCommandMenu,
    &Shisu_RunIngredientMenu,
    &Menu_RunShisuStep2Sub2,
};
extern const StepCallback g_ShisuStep2Sub2StepHandlers[5] = {
    &Menu_SetState, &Shisu_WaitModelsReady, &Shisu_StartColorFade, &Shisu_FadeColorsUp, &Shisu_StepColorFade,
};
extern const StepCallback g_ShisuBaseModeHandlers[5] = {
    &Menu_DoNothing__emi_etc_shisu_00, &Shisu_TurnBaseRight, &Shisu_TurnBaseStep, &Shisu_DropBase, &Shisu_BaseHold,
};
extern const StepCallback g_ShisuToppingModeHandlers[6] = {
    &Shisu_ToppingIdle, &Shisu_TurnToppingLeft, &Shisu_TurnToppingStep,
    &Shisu_ToppingFall, &Shisu_ToppingHold,     &Shisu_TurnToppingRight,
};
extern const StepCallback g_ShisuTaskStepHandlers[4] = {
    &UI_CursorDrawPanel,
    &Menu_UpdateShisuTask1,
    &Shisu_UpdateCommandPanel,
    &Menu_UpdateShisuTask3,
};
extern const StepCallback g_ShisuTask1StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task1PanelSlideOut,
    &Shisu_Task1PanelSlideIn,
};
extern const StepCallback g_ShisuTask2StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task2PanelSlideOut,
    &Menu_AdvancePanelY__emi_etc_shisu_00,
};
extern const StepCallback g_ShisuTask3StepHandlers[3] = {
    &Shisu_TaskPanelIdle,
    &Shisu_Task3PanelSlideOut,
    &Shisu_Task3PanelSetPosX,
};

extern const char g_FairyRecordFormat[4] = "%d";
extern const FairyGift g_FairyGifts[20] = {
    {1, 3, 0},   {2, 10, 0},  {4, 4, 0},   {7, 30, 0},  {8, 4, 0},    {11, 13, 0},  {16, 5, 0},
    {21, 21, 0}, {26, 22, 0}, {31, 25, 0}, {41, 26, 0}, {51, 27, 0},  {61, 28, 0},  {71, 29, 0},
    {77, 27, 3}, {78, 29, 0}, {81, 30, 0}, {91, 8, 0},  {201, 25, 3}, {500, 26, 3},
};
extern const FairyRewardRoll g_FairyExploreRewardRolls[3] = {
    {65, {30, 5, 100}},
    {55, {25, 20, 100}},
    {25, {30, 30, 15}},
};

void FairyCasino_HighLowEditBet(void) {
    auto zenny = read_at<bof3::u32>(g_SaveData, kSaveZennyOffset);
    commu::edit_casino_bet(&g_CasinoStake, &g_Commu02Selection, &g_Commu02Tick, &g_CommuSubSubStep__emi_etc_commu00_00,
                           g_CommuStep__emi_etc_commu00_00, g_CommuSubStep__emi_etc_commu00_00, &zenny, pad_pressed(),
                           g_InputMasks[7], g_InputMasks[8], get_scratch(), &INPUT_GetRepeatedButtons, &SND_SEPlay,
                           &FairyCasino_DrawZennyWindow, &FairyCasino_DrawValueWindow, &FairyCasino_DrawCellUnderline);
    write_at<bof3::u32>(g_SaveData, kSaveZennyOffset, zenny);
}

} // extern "C"
