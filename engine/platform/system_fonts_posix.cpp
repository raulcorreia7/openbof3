#include <engine/platform/system_fonts.hpp>

namespace platform {

SystemFontPaths DefaultSystemFontPaths() {
#if defined(__APPLE__)
    return {
        .primary =
            {
                "/System/Library/Fonts/Supplemental/Arial.ttf",
                "/System/Library/Fonts/Helvetica.ttc",
                "/System/Library/Fonts/Hiragino Sans GB.ttc",
            },
        .fallbacks =
            {
                "/System/Library/Fonts/Hiragino Sans GB.ttc",
                "/System/Library/Fonts/AppleSDGothicNeo.ttc",
                "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
                "/System/Library/Fonts/Supplemental/Arial.ttf",
            },
    };
#elif defined(__ANDROID__)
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
#else
    return {
        .primary =
            {
                "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                "/usr/share/fonts/TTF/DejaVuSans.ttf",
                "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
            },
        .fallbacks =
            {
                "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                "/usr/share/fonts/noto/NotoSansArabic-Regular.ttf",
                "/usr/share/fonts/noto/NotoNaskhArabic-Regular.ttf",
                "/usr/share/fonts/noto/NotoSansHebrew-Regular.ttf",
                "/usr/share/fonts/noto/NotoSansDevanagari-Regular.ttf",
                "/usr/share/fonts/noto/NotoSansThai-Regular.ttf",
                "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                "/usr/share/fonts/TTF/DejaVuSans.ttf",
                "/usr/share/fonts/Adwaita/AdwaitaSans-Regular.ttf",
            },
    };
#endif
}

} // namespace platform
