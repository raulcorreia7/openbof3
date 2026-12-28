#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <filesystem>
#include <vector>

namespace platform::internal {

[[nodiscard]] core::u64 NowNs() noexcept;
[[nodiscard]] core::u64 SaturatingDebounceNs(core::u64 debounce_ms) noexcept;
[[nodiscard]] core::Str GenericPathToUtf8(const std::filesystem::path& path);
[[nodiscard]] bool WithinDebounceWindow(core::u64 debounce_ns, core::u64 last_poll_ns, core::u64 now) noexcept;
[[nodiscard]] bool IsSafeRelativePath(const std::filesystem::path& relative);
[[nodiscard]] bool EventLess(const io::FileChangeEvent& a, const io::FileChangeEvent& b) noexcept;
void DeduplicateEvents(std::vector<io::FileChangeEvent>& events);

} // namespace platform::internal
