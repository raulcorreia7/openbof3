#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace platform::os {

enum class ModulePlatform : core::u8 {
    Windows = 0,
    Linux,
    MacOS,
};

[[nodiscard]] ModulePlatform HostModulePlatform() noexcept;

[[nodiscard]] constexpr core::StrView SharedLibExtension(ModulePlatform platform = HostModulePlatform()) noexcept {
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

[[nodiscard]] constexpr core::StrView SharedLibPrefix(ModulePlatform platform = HostModulePlatform()) noexcept {
    switch (platform) {
    case ModulePlatform::Windows:
        return "";
    case ModulePlatform::MacOS:
    case ModulePlatform::Linux:
        return "lib";
    }
    return "lib";
}

[[nodiscard]] core::Str FormatModuleFilename(core::StrView stem, ModulePlatform platform = HostModulePlatform(),
                                             bool unix_lib_prefix = false);

[[nodiscard]] std::vector<core::Str> CandidateModulePaths(core::StrView path_or_stem,
                                                          ModulePlatform platform = HostModulePlatform());

[[nodiscard]] core::Str ResolveModulePath(core::StrView path_or_stem);

[[nodiscard]] core::Expected<core::Str, core::Str> CreatePrivateTempDir(core::StrView prefix = "engine_tmp_");

[[nodiscard]] core::Str CopyLibraryToShadowDir(core::StrView source_path, core::StrView private_dir,
                                               core::u64 generation, core::u64 unique_seq);

void RemoveLibraryFile(core::StrView path) noexcept;
void RemovePrivateTempDir(core::StrView dir_path) noexcept;
[[nodiscard]] bool QueryLibraryMtime(core::StrView path, core::i64& out_stamp) noexcept;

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

    [[nodiscard]] bool Open(core::StrView path) noexcept;
    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return m_handle != nullptr; }
    [[nodiscard]] bool IsLoaded() const noexcept { return m_handle != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return IsOpen(); }

    [[nodiscard]] void* Symbol(core::cstr name) const noexcept;

    template <typename Fn> [[nodiscard]] Fn SymbolAs(core::cstr name) const noexcept {
        return reinterpret_cast<Fn>(Symbol(name));
    }

    [[nodiscard]] static bool IsModuleMapped(core::StrView path_substring) noexcept;

private:
    void* m_handle = nullptr;
};

} // namespace platform::os
