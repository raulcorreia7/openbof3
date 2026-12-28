#include <engine/platform/dynlib.hpp>

namespace platform::os {

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Linux;
}

core::Expected<core::Str, core::Str> CreatePrivateTempDir(core::StrView /*prefix*/) {
    return std::unexpected(core::Str("private temp dir unsupported on this platform"));
}

bool DynLib::Open(core::StrView /*path*/) noexcept {
    Close();
    return false;
}

void DynLib::Close() noexcept {
    m_handle = nullptr;
}

void* DynLib::Symbol(core::cstr /*name*/) const noexcept {
    return nullptr;
}

bool DynLib::IsModuleMapped(core::StrView /*path_substring*/) noexcept {
    return false;
}

} // namespace platform::os
