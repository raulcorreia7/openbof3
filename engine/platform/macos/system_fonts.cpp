#include <engine/platform/system_fonts.hpp>

namespace platform {

SystemFontPaths DefaultSystemFontPaths() {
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
}

} // namespace platform
