#include "platform.hpp"

#include <emscripten/emscripten.h>

namespace web {

bool MountIdbfsSaves() noexcept {
    // clang-format off
    const int mounted = EM_ASM_INT({
        try {
            if (!FS.analyzePath('/saves').exists) {
                FS.mkdir('/saves');
            }
            if (typeof IDBFS !== 'undefined' && typeof indexedDB !== 'undefined') {
                FS.mount(IDBFS, {}, '/saves');
                Module.__idbfsReady = new Promise(function(resolve) {
                    FS.syncfs(true, function(err) {
                        if (err && typeof console !== 'undefined') {
                            console.warn('Engine IDBFS initial sync failed:', err);
                        }
                        resolve();
                    });
                });
                return 1;
            }
        } catch (e) {
            return 0;
        }
        return 0;
    });
    // clang-format on
    return mounted != 0;
}

void SyncIdbfsSaves() noexcept {
    // clang-format off
    EM_ASM({
        try {
            if (typeof IDBFS !== 'undefined' && typeof indexedDB !== 'undefined') {
                FS.syncfs(false, function(err) {
                    if (err && typeof console !== 'undefined') {
                        console.warn('Engine IDBFS persist failed:', err);
                    }
                });
            }
        } catch (e) {
            if (typeof console !== 'undefined') console.warn('Engine IDBFS sync error:', e);
        }
    });
    // clang-format on
}

bool DetectWebGpuSupport() noexcept {
    // clang-format off
    const int supported = EM_ASM_INT({
        try {
            return (typeof navigator !== 'undefined' && !!navigator.gpu) ? 1 : 0;
        } catch (e) {
            return 0;
        }
    });
    // clang-format on
    return supported != 0;
}

void StartMainLoop(FrameCallback callback, void* user_data) noexcept {
    emscripten_set_main_loop_arg(callback, user_data, 0, 0);
}

void StopMainLoop() noexcept {
    emscripten_cancel_main_loop();
}

} // namespace web
