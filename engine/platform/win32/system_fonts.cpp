#include <engine/core/utf8.hpp>
#include <engine/platform/system_fonts.hpp>

#include <cstdlib>
#include <filesystem>

namespace platform {

SystemFontPaths DefaultSystemFontPaths() {
    const wchar_t* windir_env = _wgetenv(L"WINDIR");
    const std::filesystem::path root = (windir_env != nullptr && *windir_env != L'\0')
                                           ? std::filesystem::path{windir_env}
                                           : std::filesystem::path{L"C:/Windows"};
    const core::Str fonts_dir = core::PathToUtf8(root / L"Fonts") + "/";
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
