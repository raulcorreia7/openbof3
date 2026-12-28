#pragma once

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core {

enum class ModulePlatform : u8 {
    Windows = 0,
    Linux,
    MacOS,
};

[[nodiscard]] ModulePlatform HostModulePlatform() noexcept;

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

[[nodiscard]] Str FormatModuleFilename(StrView stem, ModulePlatform platform = HostModulePlatform(),
                                       bool unix_lib_prefix = false);

[[nodiscard]] std::vector<Str> CandidateModulePaths(StrView path_or_stem,
                                                    ModulePlatform platform = HostModulePlatform());

[[nodiscard]] Str ResolveModulePath(StrView path_or_stem);

// Restricted permissions (0700 via mkdtemp on POSIX).
[[nodiscard]] Expected<Str, Str> CreatePrivateTempDir(StrView prefix = "engine_tmp_");

[[nodiscard]] Str CopyLibraryToShadowDir(StrView source_path, StrView private_dir, u64 generation, u64 unique_seq);

void RemoveLibraryFile(StrView path) noexcept;

void RemovePrivateTempDir(StrView dir_path) noexcept;

[[nodiscard]] bool QueryLibraryMtime(StrView path, i64& out_stamp) noexcept;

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

    [[nodiscard]] static bool IsModuleMapped(StrView path_substring) noexcept;

private:
    void* m_handle = nullptr;
};

} // namespace core
