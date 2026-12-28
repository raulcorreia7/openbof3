#include <engine/platform/dynlib.hpp>

#include <link.h>

namespace platform::os {

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Linux;
}

bool DynLib::IsModuleMapped(core::StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
    struct SearchCtx {
        core::StrView needle;
        bool found = false;
    };
    SearchCtx ctx{path_substring, false};
    ::dl_iterate_phdr(
        [](struct dl_phdr_info* info, core::usize, void* data) -> int {
            auto* s = static_cast<SearchCtx*>(data);
            if (info != nullptr && info->dlpi_name != nullptr && info->dlpi_name[0] != '\0') {
                if (core::StrView{info->dlpi_name}.contains(s->needle)) {
                    s->found = true;
                    return 1;
                }
            }
            return 0;
        },
        &ctx);
    return ctx.found;
}

} // namespace platform::os
