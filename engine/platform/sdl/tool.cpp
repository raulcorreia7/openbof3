#include <engine/platform/process.hpp>

#include <format>

#ifdef ENGINE_HAS_SDL3
  #include <engine/core/raii/scope_exit.hpp>

  #include <SDL3/SDL.h>
#endif

namespace platform {

core::Expected<void, core::Str> RunTool(const std::vector<core::Str>& argv) {
    if (argv.empty() || argv.front().empty()) return std::unexpected(core::Str{"Missing tool name"});
#ifdef ENGINE_HAS_SDL3
    std::vector<core::cstr> args;
    args.reserve(argv.size() + 1u);
    for (const auto& arg : argv) args.push_back(arg.c_str());
    args.push_back(nullptr);

    const auto props = SDL_CreateProperties();
    if (!props) return std::unexpected(core::Str{SDL_GetError()});
    const auto cleanup = core::raii::MakeScopeExit([&] { SDL_DestroyProperties(props); });
    if (!SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, static_cast<void*>(args.data())) ||
        !SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP) ||
        !SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true)) {
        return std::unexpected(core::Str{SDL_GetError()});
    }
    auto* process = SDL_CreateProcessWithProperties(props);
    if (!process) return std::unexpected(core::Str{SDL_GetError()});
    const auto close = core::raii::MakeScopeExit([&] { SDL_DestroyProcess(process); });
    int status = -1;
    core::usize size = 0;
    auto* text = static_cast<char*>(SDL_ReadProcess(process, &size, &status));
    const auto release = core::raii::MakeScopeExit([&] { SDL_free(text); });
    if (status < 0) return std::unexpected(core::Str{SDL_GetError()});
    if (status != 0 && text && size != 0u) return std::unexpected(core::Str{text, size});
#else
    const auto result = os::SpawnAndWait(argv);
    if (!result) return std::unexpected(result.error());
    const int status = *result;
#endif
    if (status != 0) return std::unexpected(std::format("{} exited with code {}", argv.front(), status));
    return {};
}

} // namespace platform
