#include "platform.hpp"

#include <engine/core/log/log.hpp>

#include <emscripten/emscripten.h>

namespace web {

void InstallConsoleLogSink() noexcept {
    core::SetStructuredLogSink([](const core::LogRecord& record, void*) {
        core::i32 severity = EM_LOG_DEBUG;
        switch (record.level) {
        case core::LogLevel::Off:
            return;
        case core::LogLevel::Trace:
        case core::LogLevel::Debug:
            break;
        case core::LogLevel::Info:
            severity = EM_LOG_INFO;
            break;
        case core::LogLevel::Warn:
            severity = EM_LOG_WARN;
            break;
        case core::LogLevel::Error:
            severity = EM_LOG_ERROR;
            break;
        }
        emscripten_log(EM_LOG_CONSOLE | severity, "[%s] [%s] %s", record.level_name.CStr(), record.channel_name.CStr(),
                       record.message.CStr());
    });
}

bool SyncSaveStorage(SaveSync operation) noexcept {
    // IDBFS syncs the entire mount. Writes wait for hydration and the previous transaction.
    // clang-format off
    return EM_ASM_INT({
        const sync = function(populate) {
            return new Promise(function(resolve, reject) {
                FS.syncfs(populate, function(err) {
                    if (err) reject(err);
                    else resolve(true);
                });
            }).catch(function(err) {
                console.warn('Engine IDBFS sync failed:', err);
                return false;
            });
        };
        if ($0) {
            try {
                if (!FS.analyzePath('/saves').exists) FS.mkdir('/saves');
                if (typeof IDBFS === 'undefined' || typeof indexedDB === 'undefined') return 0;
                FS.mount(IDBFS, {}, '/saves');
                Module.__idbfsReady = sync(true);
            } catch (e) {
                return 0;
            }
        } else {
            if (!Module.__idbfsReady) return 0;
            const prior = Promise.all([Module.__idbfsReady, Module.__idbfsSaved]);
            Module.__idbfsSaved = prior.then(function([hydrated]) {
                return hydrated && sync(false);
            });
        }
        return 1;
    }, operation == SaveSync::Load) != 0;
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
    emscripten_set_main_loop_arg(callback, user_data, 0, false);
}

void StopMainLoop() noexcept {
    emscripten_cancel_main_loop();
}

} // namespace web
