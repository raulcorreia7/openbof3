#pragma once

// Cross-platform RAII dynamic library loader and private temporary directory/shadow helpers (core).
// Zero OS-specific or filesystem headers in public API (POSIX dlopen/dl_iterate_phdr and Win32 LoadLibraryW live
// in .cpp).

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <vector>

namespace core {

enum class ModulePlatform : u8 {
    Windows = 0,
    Linux,
    MacOS,
};

[[nodiscard]] constexpr ModulePlatform HostModulePlatform() noexcept {
#if defined(_WIN32)
    return ModulePlatform::Windows;
#elif defined(__APPLE__)
    return ModulePlatform::MacOS;
#else
    return ModulePlatform::Linux;
#endif
}

[[nodiscard]] constexpr StrView SharedLibExtension(ModulePlatform platform = HostModulePlatform()) noexcept {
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

[[nodiscard]] constexpr StrView SharedLibPrefix(ModulePlatform platform = HostModulePlatform()) noexcept {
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
[[nodiscard]] Str FormatModuleFilename(StrView stem, ModulePlatform platform = HostModulePlatform(),
                                       bool unix_lib_prefix = false);

// Produces ordered cross-platform candidate paths for a module stem or path (handles game.dll/.so/.dylib & lib prefix).
[[nodiscard]] std::vector<Str> CandidateModulePaths(StrView path_or_stem,
                                                    ModulePlatform platform = HostModulePlatform());

// Resolves `path_or_stem` to the first existing shared library on disk for the current host platform.
[[nodiscard]] Str ResolveModulePath(StrView path_or_stem);

// Creates a private process-owned temporary directory with restricted permissions (0700 via mkdtemp on POSIX).
[[nodiscard]] Expected<Str, Str> CreatePrivateTempDir(StrView prefix = "engine_tmp_");

// Copies a shared library into `private_dir` under a generation/sequence-qualified shadow filename.
// Returns an empty string when the source is missing or the copy fails.
[[nodiscard]] Str CopyLibraryToShadowDir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq);

// Removes a shadow library file (errors ignored).
void RemoveLibraryFile(StrView path) noexcept;

// Removes a private temporary directory tree created by create_private_temp_dir (errors ignored).
void RemovePrivateTempDir(StrView dir_path) noexcept;

// Reads the modification stamp of `path` for hot-reload polling. Returns false when it cannot be queried;
// two successful reads of the same modification time compare equal.
[[nodiscard]] bool QueryLibraryMtime(StrView path, i64& out_stamp) noexcept;

// RAII dynamic shared library handle (non-copyable, movable).
class DynLib {
public:
    DynLib() noexcept = default;
    ~DynLib() noexcept { Close(); }

    DynLib(const DynLib&) = delete;
    DynLib& operator=(const DynLib&) = delete;

    DynLib(DynLib&& other) noexcept : m_handle(other.m_handle) { other.m_handle = nullptr; }
    DynLib& operator=(DynLib&& other) noexcept {
        if (this != &other) {
            Close();
            m_handle = other.m_handle;
            other.m_handle = nullptr;
        }
        return *this;
    }

    [[nodiscard]] bool Open(StrView path) noexcept;
    void Close() noexcept;
    [[nodiscard]] void* Symbol(cstr name) const noexcept;
    [[nodiscard]] bool IsLoaded() const noexcept { return m_handle != nullptr; }

    // Verifies whether a module matching `path_substring` is currently mapped in this process.
    [[nodiscard]] static bool IsModuleMapped(StrView path_substring) noexcept;

private:
    void* m_handle = nullptr;
};

} // namespace core
