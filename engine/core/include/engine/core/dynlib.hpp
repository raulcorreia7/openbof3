#pragma once

// Cross-platform RAII dynamic library loader and private temporary directory/shadow helpers (engine::core).
// Zero OS-specific or filesystem headers in public API (POSIX dlopen/dl_iterate_phdr and Win32 LoadLibraryW live
// in .cpp).

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace engine::core {

enum class ModulePlatform : u8 {
    Windows = 0,
    Linux,
    MacOS,
};

[[nodiscard]] constexpr ModulePlatform host_module_platform() noexcept {
#if defined(_WIN32)
    return ModulePlatform::Windows;
#elif defined(__APPLE__)
    return ModulePlatform::MacOS;
#else
    return ModulePlatform::Linux;
#endif
}

[[nodiscard]] constexpr StrView shared_lib_extension(ModulePlatform platform = host_module_platform()) noexcept {
    switch (platform) {
    case ModulePlatform::Windows:
        return ".dll";
    case ModulePlatform::MacOS:
        return ".dylib";
    case ModulePlatform::Linux:
        return ".so";
    }
    return ".so";
}

[[nodiscard]] constexpr StrView shared_lib_prefix(ModulePlatform platform = host_module_platform()) noexcept {
    switch (platform) {
    case ModulePlatform::Windows:
        return "";
    case ModulePlatform::MacOS:
    case ModulePlatform::Linux:
        return "lib";
    }
    return "lib";
}

// Formats a canonical cross-platform module filename (e.g. game.dll / game.so / libgame.so / game.dylib /
// libgame.dylib).
[[nodiscard]] Str format_module_filename(StrView stem, ModulePlatform platform = host_module_platform(),
                                         bool unix_lib_prefix = false);

// Produces ordered cross-platform candidate paths for a module stem or path (handles game.dll/.so/.dylib & lib prefix).
[[nodiscard]] std::vector<Str> candidate_module_paths(StrView path_or_stem,
                                                      ModulePlatform platform = host_module_platform());

// Resolves `path_or_stem` to the first existing shared library on disk for the current host platform.
[[nodiscard]] Str resolve_module_path(StrView path_or_stem);

// Creates a private process-owned temporary directory with restricted permissions (0700 via mkdtemp on POSIX).
[[nodiscard]] Expected<Str, Str> create_private_temp_dir(StrView prefix = "engine_tmp_");

// Copies a shared library into `private_dir` under a generation/sequence-qualified shadow filename.
// Returns an empty string when the source is missing or the copy fails.
[[nodiscard]] Str copy_library_to_shadow_dir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq);

// Removes a shadow library file (errors ignored).
void remove_library_file(StrView path) noexcept;

// Removes a private temporary directory tree created by create_private_temp_dir (errors ignored).
void remove_private_temp_dir(StrView dir_path) noexcept;

// Reads the modification stamp of `path` for hot-reload polling. Returns false when it cannot be queried;
// two successful reads of the same modification time compare equal.
[[nodiscard]] bool query_library_mtime(StrView path, i64& out_stamp) noexcept;

// RAII dynamic shared library handle (non-copyable, movable).
class DynLib {
public:
    DynLib() noexcept = default;
    ~DynLib() noexcept { close(); }

    DynLib(const DynLib&) = delete;
    DynLib& operator=(const DynLib&) = delete;

    DynLib(DynLib&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    DynLib& operator=(DynLib&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    [[nodiscard]] bool open(StrView path) noexcept;
    void close() noexcept;
    [[nodiscard]] void* symbol(cstr name) const noexcept;
    [[nodiscard]] bool is_loaded() const noexcept { return handle_ != nullptr; }

    // Verifies whether a module matching `path_substring` is currently mapped in this process.
    [[nodiscard]] static bool is_module_mapped(StrView path_substring) noexcept;

private:
    void* handle_ = nullptr;
};

} // namespace engine::core
