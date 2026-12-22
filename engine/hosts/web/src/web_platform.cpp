#include "web_platform.hpp"

#include <emscripten/emscripten.h>

namespace web {

bool mount_idbfs_saves() noexcept {
    // clang-format off
    const int mounted = EM_ASM_INT({
        try {
            if (!FS.analyzePath('/saves').exists) {
                FS.mkdir('/saves');
            }
            if (typeof IDBFS !== 'undefined' && typeof indexedDB !== 'undefined') {
                FS.mount(IDBFS, {}, '/saves');
                FS.syncfs(true, function(err) {
                    if (err && typeof console !== 'undefined') {
                        console.warn('OpenBOF IDBFS initial sync failed:', err);
                    }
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

void sync_idbfs_saves() noexcept {
    // clang-format off
    EM_ASM({
        try {
            if (typeof IDBFS !== 'undefined' && typeof indexedDB !== 'undefined') {
                FS.syncfs(false, function(err) {
                    if (err && typeof console !== 'undefined') {
                        console.warn('OpenBOF IDBFS persist failed:', err);
                    }
                });
            }
        } catch (e) {}
    });
    // clang-format on
}

void start_main_loop(FrameCallback callback, void* user_data) noexcept {
    emscripten_set_main_loop_arg(callback, user_data, 0, 0);
}

void stop_main_loop() noexcept {
    emscripten_cancel_main_loop();
}

} // namespace web
