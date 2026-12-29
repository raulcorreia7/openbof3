#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

#include <filesystem>

namespace platform {

core::u64 QuerySystemRamMb() noexcept {
    return os::QueryHostRamMb();
}

core::Str ResolveDefaultModulePath(core::StrView compiled, core::StrView argv0) {
    if (compiled.empty()) return {};
    namespace fs = std::filesystem;
    const fs::path module = core::PathFromUtf8(compiled);
    if (module.empty()) return {};
    if (module.is_absolute()) return core::Str{compiled};

    fs::path base;
    if (const core::Str exe_dir = os::ExecutableDir(); !exe_dir.empty()) {
        base = core::PathFromUtf8(exe_dir);
    }
    if (base.empty()) {
        const fs::path argv_path = core::PathFromUtf8(argv0.empty() ? core::StrView{"engine"} : argv0);
        if (argv_path.empty()) return {};
        std::error_code ec;
        base = fs::absolute(argv_path, ec).parent_path();
        if (ec || base.empty()) return core::Str{compiled};
    }
    return core::PathToUtf8((base / ".." / "lib" / module).lexically_normal());
}

} // namespace platform
