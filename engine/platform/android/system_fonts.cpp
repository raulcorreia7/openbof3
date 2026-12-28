#include <engine/platform/system_fonts.hpp>

namespace platform {

SystemFontPaths DefaultSystemFontPaths() {
    return {
        .primary =
            {
                "/system/fonts/Roboto-Regular.ttf",
                "/system/fonts/NotoSansCJK-Regular.ttc",
                "/system/fonts/DroidSansFallback.ttf",
            },
        .fallbacks =
            {
                "/system/fonts/NotoSansCJK-Regular.ttc",
                "/system/fonts/NotoSansArabic-Regular.ttf",
                "/system/fonts/DroidSansFallback.ttf",
                "/system/fonts/Roboto-Regular.ttf",
            },
    };
}

} // namespace platform
