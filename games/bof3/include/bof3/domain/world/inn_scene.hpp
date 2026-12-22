#pragma once

#include <bof3/domain/world/field_layout.hpp>

namespace bof3::domain::world {

inline constexpr usize kWindowEffectThreadStateOffset = 2u * kSysThreadStride;
inline constexpr usize kThread0StateOffset = 0x60u;
inline constexpr usize kSaveSceneEventModeOffset = 0x13u;
inline constexpr usize kSaveSceneEventStepOffset = 0x14u;
inline constexpr usize kSaveSceneEventSelectionOffset = 0x15u;

inline constexpr u16 kGameModeField = 2u;
inline constexpr u16 kGameModeShop = 7u;
inline constexpr u8 kAreaDrawAllFlags = 0x1Fu;
inline constexpr u8 kUIModeFadeOut = 0u;
inline constexpr u8 kSceneEventNone = 0u;

enum class InnStep : i8 {
    RestFadeOut = 0,
    RestHeal = 1,
    RestResume = 2,
    RestFinish = 3,
    WaitBeforeSave = 5,
    OpenSave = 6,
    WaitSaveClose = 7,
    ShowMessage = 10,
    Finish = 11,
    RestSaveFadeOut = 20,
    RestSaveHeal = 21,
    RestSaveResume = 22,
    RestSaveFinish = 23,
};

struct InnSceneContext {
    u8* save_data = nullptr;
    u8* sys_threads = nullptr;
    u8* area_draw_flags = nullptr;
    i8* menu_font_param = nullptr;
    u8* shop_screen_type = nullptr;
    u8* menu_step = nullptr;
    u8* shop_stock_param = nullptr;
    VoidFn set_script_active = nullptr;
    VoidFn clear_script_active = nullptr;
    U8Fn ui_mode_set = nullptr;
    VoidFn rebuild_party_stats = nullptr;
    I32VoidFn bgm_pause = nullptr;
    I32VoidFn bgm_resume = nullptr;
    VoidFn xa_start_stream = nullptr;
    I32Fn xa_is_idle = nullptr;
    I32VoidFn message_start_area = nullptr;
};

[[nodiscard]] inline bool is_window_effect_busy(const u8* sys_threads) noexcept {
    return read_at<u16>(sys_threads, kWindowEffectThreadStateOffset) != 0u;
}

inline void open_inn_save_menu(const InnSceneContext& ctx, InnStep next_step) noexcept {
    *ctx.menu_font_param = -2;
    *ctx.shop_screen_type = 1u;
    write_at<u16>(ctx.sys_threads, kThread0StateOffset, kGameModeShop);
    *ctx.menu_step = 0u;
    *ctx.shop_stock_param = 0u;
    write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(next_step));
}

inline void run_inn_rest_step(i8 step, const InnSceneContext& ctx) {
    const bool open_save_after = step >= static_cast<i8>(InnStep::RestSaveFadeOut);
    const i8 phase = open_save_after ? static_cast<i8>(step - 20) : step;
    if (phase == 0) {
        ctx.set_script_active();
        ctx.ui_mode_set(kUIModeFadeOut);
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if (phase == 1 && !is_window_effect_busy(ctx.sys_threads)) {
        *ctx.area_draw_flags = 0u;
        ctx.rebuild_party_stats();
        ctx.bgm_pause(read_at<u8>(ctx.save_data, kSaveBgmIdOffset));
        ctx.xa_start_stream();
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if (phase == 2 && (ctx.xa_is_idle() & 0xFF) != 0) {
        ctx.bgm_resume(read_at<u8>(ctx.save_data, kSaveBgmIdOffset));
        ctx.ui_mode_set(kUIModeFadeIn);
        *ctx.area_draw_flags = kAreaDrawAllFlags;
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(step + 1));
    } else if (phase == 3 && !is_window_effect_busy(ctx.sys_threads)) {
        if (open_save_after) {
            open_inn_save_menu(ctx, InnStep::OpenSave);
        } else {
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(InnStep::ShowMessage));
        }
    }
}

inline void run_inn_scene(const InnSceneContext& ctx) {
    const auto step = read_at<i8>(ctx.save_data, kSaveSceneEventStepOffset);
    if ((step >= 0 && step <= 3) || (step >= 20 && step <= 23)) {
        run_inn_rest_step(step, ctx);
        return;
    }
    switch (static_cast<InnStep>(step)) {
    case InnStep::WaitBeforeSave:
        if (ctx.sys_threads[kThread0RequestOffset] != kGameRequestMessage) {
            ctx.set_script_active();
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(InnStep::OpenSave));
        }
        break;
    case InnStep::OpenSave:
        open_inn_save_menu(ctx, InnStep::WaitSaveClose);
        break;
    case InnStep::WaitSaveClose:
        if (read_at<u16>(ctx.sys_threads, kThread0StateOffset) == kGameModeField) {
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(InnStep::ShowMessage));
        }
        break;
    case InnStep::ShowMessage: {
        const auto sel = read_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset);
        if (sel != 0xFFu) {
            ctx.message_start_area(sel);
            ctx.sys_threads[kThread0RequestOffset] = kGameRequestMessage;
        }
        write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, static_cast<i8>(InnStep::Finish));
        break;
    }
    case InnStep::Finish:
        if (ctx.sys_threads[kThread0RequestOffset] != kGameRequestMessage) {
            ctx.clear_script_active();
            write_at<u8>(ctx.save_data, kSaveSceneEventModeOffset, kSceneEventNone);
            write_at<i8>(ctx.save_data, kSaveSceneEventStepOffset, 0);
            write_at<u8>(ctx.save_data, kSaveSceneEventSelectionOffset, 0u);
        }
        break;
    default:
        break;
    }
}

} // namespace bof3::domain::world
