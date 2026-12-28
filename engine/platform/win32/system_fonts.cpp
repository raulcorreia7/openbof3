#include <engine/platform/system_fonts.hpp>

#include <cstdlib>

namespace platform {

SystemFontPaths DefaultSystemFontPaths() {
    const char* windir_env = std::getenv("WINDIR");
    const core::Str fonts_dir =
        core::Str(windir_env != nullptr && *windir_env != '\0' ? windir_env : "C:/Windows") + "/Fonts/";
    return {
        .primary =
            {
                fonts_dir + "segoeui.ttf",
                fonts_dir + "arial.ttf",
                fonts_dir + "YuGothR.ttc",
                fonts_dir + "msgothic.ttc",
            },
        .fallbacks =
            {
                fonts_dir + "YuGothR.ttc",
                fonts_dir + "msgothic.ttc",
                fonts_dir + "malgun.ttf",
                fonts_dir + "seguisym.ttf",
                fonts_dir + "arial.ttf",
            },
    };
}

} // namespace platform
