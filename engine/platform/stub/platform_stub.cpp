#include <engine/core/constants.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/process.hpp>
#include <engine/platform/system_fonts.hpp>
#include <engine/platform/udp_socket.hpp>

#if !defined(__EMSCRIPTEN__)
  #include <engine/platform/dynlib.hpp>
  #include <engine/platform/vm.hpp>

  #include <algorithm>
  #include <bit>
  #include <cstdlib>
  #include <cstring>
#endif

namespace platform {

core::Str DefaultUserDataDir(core::StrView /*app_name*/) {
    return {};
}

SystemFontPaths DefaultSystemFontPaths() {
    return {};
}

namespace os {

bool SupportsPreciseSleep() noexcept {
    return false;
}

SleepMargins AdaptiveSleepMargins() noexcept {
    return {};
}

void SleepBlockingNs(core::i64 /*sleep_ns*/) noexcept {}

core::u32 QueryHostCacheLineBytes() noexcept {
    return static_cast<core::u32>(core::kDestructiveInterferenceBytes);
}

core::u64 QueryHostRamMb() noexcept {
    return 0u;
}

core::Str ExecutableDir() {
    return {};
}

namespace internal {

core::Expected<int, core::Str> SpawnAndWaitOs(const std::vector<core::Str>&) {
    return std::unexpected(core::Str{"process: spawning is unsupported on this platform"});
}

} // namespace internal

core::Expected<core::usize, UdpError> UdpSocket::SendTo(UdpAddress, core::ByteSpan) const {
    return std::unexpected(UdpError::UnsupportedPlatform);
}

core::Opt<UdpReceived> UdpSocket::PollReceive(core::MutByteSpan) const {
    return std::nullopt;
}

void UdpSocket::Close() noexcept {
    m_handle = kInvalidHandle;
}

core::Expected<UdpSocket, UdpError> OpenUdpSocket(UdpAddress) {
    return std::unexpected(UdpError::UnsupportedPlatform);
}

#if !defined(__EMSCRIPTEN__)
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
#endif

} // namespace os

#if !defined(__EMSCRIPTEN__)
namespace memory {

void* Alloc(core::usize size, core::usize align) noexcept {
    const core::usize effective_align = std::bit_ceil(std::max<core::usize>(align, sizeof(void*)));
    const core::usize rem = size % effective_align;
    const core::usize padded = size == 0u ? effective_align : (rem == 0u ? size : size + (effective_align - rem));
    return std::aligned_alloc(effective_align, padded);
}

void Free(void* ptr) noexcept {
    std::free(ptr);
}

void Purge() noexcept {}

constexpr core::usize kDefaultStubPageBytes = core::usize{4} * core::kBytesPerKiB;

core::usize PageSize() noexcept {
    return kDefaultStubPageBytes;
}

void* ReservePages(core::usize size) noexcept {
    if (size == 0) return nullptr;
    return std::calloc(1, size);
}

bool CommitPages(void* ptr, core::usize size) noexcept {
    return ptr != nullptr && size > 0;
}

bool DecommitPages(void* ptr, core::usize size) noexcept {
    if (ptr == nullptr || size == 0) return false;
    std::memset(ptr, 0, size);
    return true;
}

void ReleasePages(void* ptr, core::usize /*size*/) noexcept {
    std::free(ptr);
}

} // namespace memory
#endif

} // namespace platform
