#pragma once

#include <engine/core/utf8.hpp>
#include <engine/platform/fs/backend.hpp>
#include <engine/platform/fs/files.hpp>

#include <expected>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform::backend {

inline constexpr core::usize dword_max = static_cast<core::usize>(std::numeric_limits<DWORD>::max());
inline constexpr DWORD directory_access = FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES;
inline constexpr DWORD directory_share = FILE_SHARE_READ | FILE_SHARE_WRITE; // no FILE_SHARE_DELETE: pinned
inline constexpr DWORD directory_flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
inline constexpr DWORD file_share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

class handle {
public:
    explicit handle(HANDLE value = INVALID_HANDLE_VALUE) noexcept : value_(value) {}
    handle(handle&& other) noexcept : value_(other.release()) {}
    handle& operator=(handle&& other) noexcept;
    handle(const handle&) = delete;
    handle& operator=(const handle&) = delete;
    ~handle();

    [[nodiscard]] HANDLE get() const noexcept { return value_; }
    [[nodiscard]] HANDLE release() noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;

private:
    HANDLE value_;
};

struct directory_node {
    directory_node(handle held, std::wstring path, directory_handle parent)
        : handle_(std::move(held)), path_(std::move(path)), parent_(std::move(parent)) {}

    handle handle_;
    std::wstring path_;
    directory_handle parent_;
};

struct opened_file {
    handle file;
    core::u64 size;
};

[[nodiscard]] io::VfsError error_of(unsigned long error) noexcept;
[[nodiscard]] std::wstring temporary_path(std::wstring_view path, core::u64 instance, core::u64 sequence);

} // namespace platform::backend

namespace platform::backend::detail {

[[nodiscard]] std::expected<std::wstring, io::VfsError> host_path(const std::filesystem::path& path);
[[nodiscard]] std::wstring join_path(const std::wstring& base, std::wstring_view name);
[[nodiscard]] std::expected<std::wstring, io::VfsError> component_name(std::string_view text);
[[nodiscard]] std::expected<EntryStatus, io::VfsError> status_of_handle(HANDLE file);
[[nodiscard]] std::expected<EntryStatus, io::VfsError> status_at_path(const std::wstring& path);
[[nodiscard]] std::expected<opened_file, io::VfsError> open_regular_at_path(const std::wstring& path);
[[nodiscard]] std::expected<void, DWORD> replace_file_native(const std::wstring& target, const std::wstring& temporary,
                                                             std::span<const std::byte> bytes);
[[nodiscard]] std::expected<opened_file, io::VfsError> open_path_file(const std::filesystem::path& path);

} // namespace platform::backend::detail

namespace platform::backend {} // namespace platform::backend
