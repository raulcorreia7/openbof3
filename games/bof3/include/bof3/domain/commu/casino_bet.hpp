#pragma once

#include <bof3/domain/menu/shop_list_cursor.hpp>

namespace bof3::domain::commu {

inline constexpr usize kBetDigitCount = 3u;
inline constexpr i32 kBetHundreds = 100;
inline constexpr i32 kBetTens = 10;
inline constexpr i32 kBetMaxStake = 100;
inline constexpr i32 kBetMaxDigit = 9;
inline constexpr i32 kBetMinDigit = 0;
inline constexpr u32 kBetSeConfirmOffset = 2u;
inline constexpr u32 kBetSeAcceptOffset = 4u;
inline constexpr u8 kBetAcceptTick = 4u;
inline constexpr u8 kBetAcceptStepAdvance = 1u;
inline constexpr u8 kBetCancelStepAdvance = 2u;
inline constexpr u8 kBetDrawStep = 1u;
inline constexpr u8 kBetDrawSubStep = 2u;
inline constexpr i32 kBetZennyX = 0x6E;
inline constexpr i32 kBetZennyY = 0x48;
inline constexpr i32 kBetValueX = 0x6E;
inline constexpr i32 kBetValueY = 0x74;
inline constexpr i32 kBetUnderlineBaseX = 0xB4;
inline constexpr i32 kBetUnderlineStepX = 8;
inline constexpr i32 kBetUnderlineY = 0x99;

inline void unpack_bet_digits(i32 stake, u8* digits) noexcept {
    const i8 val = static_cast<i8>(stake);
    digits[2] = static_cast<u8>(val / kBetHundreds);
    const i8 rest = static_cast<i8>(val % kBetHundreds);
    digits[1] = static_cast<u8>(rest / kBetTens);
    digits[0] = static_cast<u8>(rest % kBetTens);
}

inline void apply_bet_direction(i32 input, u8* selection, u8* digits) noexcept {
    const i8 max_cell = static_cast<i8>(kBetDigitCount - 1u);
    if ((input & menu::kPadLeft) != 0) {
        const i8 sel = static_cast<i8>(*selection + 1u);
        *selection = static_cast<u8>(sel >= static_cast<i8>(kBetDigitCount) ? 0 : sel);
        return;
    }
    if ((input & menu::kPadRight) != 0) {
        const i8 sel = static_cast<i8>(*selection - 1u);
        *selection = static_cast<u8>(sel < 0 ? max_cell : sel);
        return;
    }
    const usize cell = static_cast<usize>(static_cast<i8>(*selection));
    const i8 current = static_cast<i8>(digits[cell]);
    if ((input & menu::kPadDown) != 0) {
        const i8 digit = static_cast<i8>(current - 1);
        digits[cell] = static_cast<u8>(digit < kBetMinDigit ? kBetMaxDigit : digit);
    } else if ((input & menu::kPadUp) != 0) {
        const i8 digit = static_cast<i8>(current + 1);
        digits[cell] = static_cast<u8>(digit > kBetMaxDigit ? kBetMinDigit : digit);
    }
}

inline void commit_bet_digits(i32* stake, const u32* zenny, const u8* digits) noexcept {
    const i32 price =
        static_cast<i8>(digits[2]) * kBetHundreds + static_cast<i8>(digits[1]) * kBetTens + static_cast<i8>(digits[0]);
    const i32 clamped = price < 0 ? 0 : (price > kBetMaxStake ? kBetMaxStake : price);
    *stake = (*zenny < static_cast<u32>(clamped)) ? static_cast<i16>(*zenny) : clamped;
}

inline void apply_bet_confirm_or_cancel(i32* stake, u8* tick, u8* sub_sub_step, u32* zenny, bool confirm,
                                        void (*play_se)(u32)) noexcept {
    play_se(menu::kSeCommonBase + kBetSeConfirmOffset);
    if (confirm && *stake != 0) {
        *tick = kBetAcceptTick;
        play_se(menu::kSeCommonBase + kBetSeAcceptOffset);
        *zenny -= static_cast<u32>(*stake);
        *sub_sub_step = static_cast<u8>(*sub_sub_step + kBetAcceptStepAdvance);
    } else {
        *tick = 0u;
        *sub_sub_step = static_cast<u8>(*sub_sub_step + kBetCancelStepAdvance);
    }
}

inline void edit_casino_bet(i32* stake, u8* selection, u8* tick, u8* sub_sub_step, u8 step, u8 sub_step, u32* zenny,
                            u16 pressed, u16 confirm_mask, u16 cancel_mask, u8* scratch_bytes, i32 (*repeated)(i32),
                            void (*play_se)(u32), void (*draw_zenny)(i32, i32), void (*draw_value)(i32, i32, u32),
                            void (*draw_underline)(i32, i32)) noexcept {
    unpack_bet_digits(*stake, scratch_bytes);
    const i32 input = repeated(static_cast<i32>(pressed & menu::kPadDirectional));
    if (input != 0) {
        play_se(menu::kSeCommonBase);
        apply_bet_direction(input, selection, scratch_bytes);
        commit_bet_digits(stake, zenny, scratch_bytes);
    } else if ((pressed & confirm_mask) != 0u) {
        apply_bet_confirm_or_cancel(stake, tick, sub_sub_step, zenny, true, play_se);
    } else if ((pressed & cancel_mask) != 0u) {
        apply_bet_confirm_or_cancel(stake, tick, sub_sub_step, zenny, false, play_se);
    }

    if (step == kBetDrawStep && sub_step == kBetDrawSubStep) {
        draw_zenny(kBetZennyX, kBetZennyY);
        draw_value(kBetValueX, kBetValueY, static_cast<u32>(static_cast<u8>(*selection + 1u)));
        draw_underline(kBetUnderlineBaseX - static_cast<i32>(static_cast<i8>(*selection)) * kBetUnderlineStepX,
                       kBetUnderlineY);
    }
}

} // namespace bof3::domain::commu
