#include <foundation/host/files.hpp>
#include <foundation/paths/utf8.hpp>

#include "backend.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace foundation::types;

namespace foundation::host::backend {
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

handle& handle::operator=(handle&& other) noexcept {
    if (this != &other) {
        if (value_ != nullptr && value_ != INVALID_HANDLE_VALUE) ::CloseHandle(value_);
        value_ = other.release();
    }
    return *this;
}

handle::~handle() {
    if (value_ != nullptr && value_ != INVALID_HANDLE_VALUE) ::CloseHandle(value_);
}

HANDLE handle::release() noexcept {
    return std::exchange(value_, INVALID_HANDLE_VALUE);
}

handle::operator bool() const noexcept {
    return value_ != nullptr && value_ != INVALID_HANDLE_VALUE;
}

struct opened_file {
    handle file;
    u64 size;
};

io::vfs_error error_of(unsigned long error) noexcept {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return io::vfs_error::not_found;
    case ERROR_ACCESS_DENIED:
    case ERROR_PRIVILEGE_NOT_HELD:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_DIRECTORY:
    case ERROR_CANT_ACCESS_FILE:
    case ERROR_CANT_RESOLVE_FILENAME:
    case ERROR_NO_UNICODE_TRANSLATION:
        return io::vfs_error::denied;
    default:
        return io::vfs_error::io;
    }
}

namespace {
using io::vfs_error;

constexpr usize dword_max = static_cast<usize>(std::numeric_limits<DWORD>::max());
constexpr DWORD directory_access = FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES;
constexpr DWORD directory_share = FILE_SHARE_READ | FILE_SHARE_WRITE; // no FILE_SHARE_DELETE: pinned
constexpr DWORD directory_flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
constexpr DWORD file_share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

class find_handle {
public:
    explicit find_handle(HANDLE value) noexcept : value_(value) {}
    find_handle(const find_handle&) = delete;
    find_handle& operator=(const find_handle&) = delete;
    ~find_handle() {
        if (value_ != INVALID_HANDLE_VALUE) ::FindClose(value_);
    }

    [[nodiscard]] HANDLE get() const noexcept { return value_; }

private:
    HANDLE value_;
};

bool starts_with_ascii_case_insensitive(std::wstring_view text, std::wstring_view prefix) {
    if (text.size() < prefix.size()) return false;
    for (usize index = 0; index < prefix.size(); ++index) {
        wchar_t left = text[index];
        wchar_t right = prefix[index];
        if (left >= L'A' && left <= L'Z') left = static_cast<wchar_t>(left - L'A' + L'a');
        if (right >= L'A' && right <= L'Z') right = static_cast<wchar_t>(right - L'A' + L'a');
        if (left != right) return false;
    }
    return true;
}

bool is_ascii_letter(wchar_t value) {
    return (value >= L'A' && value <= L'Z') || (value >= L'a' && value <= L'z');
}

// Device and native object namespaces bypass normal path resolution and are never regular files.
bool is_device_namespace(std::wstring_view path) {
    if (path.starts_with(L"\\\\.\\") || path.starts_with(L"\\??\\")) return true;
    if (!path.starts_with(L"\\\\?\\")) return false;
    if (starts_with_ascii_case_insensitive(path, L"\\\\?\\UNC\\")) return false;
    const bool drive_path =
        path.size() >= 7 && is_ascii_letter(path[4]) && path[5] == L':' && (path[6] == L'\\' || path[6] == L'/');
    return !drive_path;
}

std::expected<std::wstring, vfs_error> host_path(const std::filesystem::path& path) {
    std::wstring native = path.native();
    if (native.contains(L'\0') || is_device_namespace(native)) return std::unexpected(vfs_error::denied);
    return native;
}

std::wstring join_path(const std::wstring& base, std::wstring_view name) {
    std::wstring out;
    out.reserve(base.size() + name.size() + 1);
    out.append(base);
    if (out.empty() || out.back() != L'\\') out.push_back(L'\\');
    out.append(name);
    return out;
}

std::expected<std::wstring, vfs_error> component_name(std::string_view text) {
    if (text.empty()) return std::unexpected(vfs_error::not_found);
    if (text == "." || text == "..") return std::unexpected(vfs_error::denied);
    if (text.find_first_of("\\/:") != std::string_view::npos) return std::unexpected(vfs_error::denied);
    auto path = foundation::paths::path_from_utf8(text);
    if (path.empty()) return std::unexpected(vfs_error::denied);
    return path.native();
}

std::expected<std::wstring, vfs_error> final_path_of(HANDLE handle) {
    const DWORD flags = FILE_NAME_NORMALIZED;
    std::wstring out(512, L'\0');
    for (i32 attempt = 0; attempt < 4; ++attempt) {
        const DWORD length = ::GetFinalPathNameByHandleW(handle, out.data(), static_cast<DWORD>(out.size()), flags);
        if (length == 0) return std::unexpected(error_of(::GetLastError()));
        if (static_cast<usize>(length) < out.size()) {
            out.resize(static_cast<usize>(length));
            return out;
        }
        out.resize(static_cast<usize>(length));
    }
    return std::unexpected(vfs_error::io);
}

std::expected<entry_status, vfs_error> status_of_handle(HANDLE handle) {
    if (::GetFileType(handle) != FILE_TYPE_DISK) return std::unexpected(vfs_error::denied);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(handle, &info)) return std::unexpected(error_of(::GetLastError()));
    entry_status status;
    status.reparse = (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    status.directory = !status.reparse && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const bool device = (info.dwFileAttributes & FILE_ATTRIBUTE_DEVICE) != 0;
    status.regular = !status.reparse && !status.directory && !device;
    if (status.regular)
        status.size = (static_cast<u64>(info.nFileSizeHigh) << 32) | static_cast<u64>(info.nFileSizeLow);
    return status;
}

std::expected<entry_status, vfs_error> status_at_path(const std::wstring& path) {
    handle opened(::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, file_share, nullptr, OPEN_EXISTING, directory_flags,
                                nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    return status_of_handle(opened.get());
}

std::expected<opened_file, vfs_error> open_regular_at_path(const std::wstring& path) {
    handle opened(::CreateFileW(path.c_str(), GENERIC_READ | FILE_READ_ATTRIBUTES, file_share, nullptr, OPEN_EXISTING,
                                directory_flags, nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    auto status = status_of_handle(opened.get());
    if (!status) return std::unexpected(status.error());
    if (status->reparse || !status->regular) return std::unexpected(vfs_error::denied);
    return opened_file{std::move(opened), status->size};
}

std::expected<directory_handle, vfs_error> open_child(const directory_handle& parent, std::wstring_view name,
                                                      bool create) {
    const std::wstring child_path = join_path(parent->path_, name);
    for (i32 attempt = 0; attempt < 4; ++attempt) {
        handle opened(::CreateFileW(child_path.c_str(), directory_access, directory_share, nullptr, OPEN_EXISTING,
                                    directory_flags, nullptr));
        if (opened) {
            auto status = status_of_handle(opened.get());
            if (!status) return std::unexpected(status.error());
            if (status->reparse) return std::unexpected(vfs_error::denied);
            if (!status->directory) return std::unexpected(create ? vfs_error::denied : vfs_error::not_found);
            return std::make_shared<directory_node>(std::move(opened), child_path, parent);
        }

        const DWORD error = ::GetLastError();
        if (!create) return std::unexpected(error_of(error));
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return std::unexpected(error_of(error));
        if (::CreateDirectoryW(child_path.c_str(), nullptr)) continue;
        const DWORD directory_error = ::GetLastError();
        if (directory_error == ERROR_ALREADY_EXISTS) continue;
        return std::unexpected(error_of(directory_error));
    }
    return std::unexpected(vfs_error::denied);
}

bool is_dot_name(const wchar_t* name) {
    return name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
}

std::expected<void, vfs_error> visit_entry(const directory_node& node, const WIN32_FIND_DATAW& data,
                                           const entry_visitor& visit) {
    std::string name;
    try {
        name = foundation::paths::path_to_utf8(std::filesystem::path{std::wstring(data.cFileName)});
    } catch (...) {
        return std::unexpected(vfs_error::io);
    }
    const std::wstring entry_path = join_path(node.path_, data.cFileName);
    auto status = status_at_path(entry_path);
    if (!status) {
        if (status.error() == vfs_error::not_found) return {};
        return std::unexpected(status.error());
    }
    return visit(name, *status);
}

class file_source final : public io::byte_source {
public:
    explicit file_source(opened_file file) : file_(std::move(file)) {}

    [[nodiscard]] u64 size() const noexcept override { return file_.size; }

    [[nodiscard]] std::expected<usize, io::read_error> read_at(u64 offset, std::span<std::byte> out) const override {
        if (offset > file_.size) return std::unexpected(io::read_error::out_of_range);
        const auto wanted = static_cast<usize>(std::min<u64>(out.size(), file_.size - offset));
        usize count = 0;
        while (count < wanted) {
            const u64 remaining = wanted - count;
            const DWORD chunk = remaining > dword_max ? static_cast<DWORD>(dword_max) : static_cast<DWORD>(remaining);
            const u64 position = offset + count;
            OVERLAPPED overlapped{};
            overlapped.Offset = static_cast<DWORD>(position & 0xffffffffull);
            overlapped.OffsetHigh = static_cast<DWORD>((position >> 32) & 0xffffffffull);
            DWORD received = 0;
            // Explicit offsets keep parallel reads on one handle independent and leave its file position alone.
            if (!::ReadFile(file_.file.get(), out.data() + count, chunk, &received, &overlapped))
                return std::unexpected(io::read_error::source_failed);
            // A file that shrank after it was opened cannot keep the size it promised.
            if (received == 0) return std::unexpected(io::read_error::source_failed);
            count += static_cast<usize>(received);
        }
        return count;
    }

private:
    opened_file file_;
};

} // namespace

std::expected<directory_handle, io::vfs_error> open_root(const std::filesystem::path& path, root_access access) {
    if (access == root_access::write) {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        if (error) return std::unexpected(error_of(static_cast<DWORD>(error.value())));
    }
    auto native = host_path(path);
    if (!native) return std::unexpected(native.error());
    handle opened(::CreateFileW(native->c_str(), directory_access, directory_share, nullptr, OPEN_EXISTING,
                                access == root_access::write ? directory_flags : FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    auto status = status_of_handle(opened.get());
    if (!status) return std::unexpected(status.error());
    if (!status->directory) return std::unexpected(io::vfs_error::denied);
    auto path_on_disk = final_path_of(opened.get());
    if (!path_on_disk) return std::unexpected(path_on_disk.error());
    return std::make_shared<directory_node>(std::move(opened), std::move(*path_on_disk), nullptr);
}

std::expected<directory_handle, io::vfs_error> open_directory(const directory_handle& root, std::string_view relative,
                                                              bool create) {
    if (!root) return std::unexpected(io::vfs_error::io);
    auto current = root;
    if (relative.empty()) return current;

    usize start = 0;
    for (;;) {
        const auto slash = relative.find('/', start);
        const auto end = slash == std::string_view::npos ? relative.size() : slash;
        auto name = component_name(relative.substr(start, end - start));
        if (!name) return std::unexpected(name.error());
        auto child = open_child(current, *name, create);
        if (!child) return std::unexpected(child.error());
        current = std::move(*child);
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return current;
}

std::expected<void, io::vfs_error> for_each_entry(const directory_handle& opened, const entry_visitor& visit) {
    if (!opened) return std::unexpected(io::vfs_error::io);
    const auto& node = *opened;
    const std::wstring pattern = join_path(node.path_, L"*");
    WIN32_FIND_DATAW data{};
    HANDLE raw = ::FindFirstFileExW(pattern.c_str(), FindExInfoStandard, &data, FindExSearchNameMatch, nullptr, 0);
    if (raw == INVALID_HANDLE_VALUE) {
        const DWORD error = ::GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES) return {};
        return std::unexpected(error_of(error));
    }
    find_handle listing(raw);
    for (;;) {
        if (!is_dot_name(data.cFileName)) {
            auto result = visit_entry(node, data, visit);
            if (!result) return result;
        }
        if (!::FindNextFileW(listing.get(), &data)) {
            const DWORD error = ::GetLastError();
            if (error == ERROR_NO_MORE_FILES) return {};
            return std::unexpected(error_of(error));
        }
    }
}

std::expected<entry_status, io::vfs_error> stat_entry(const directory_handle& opened, std::string_view name) {
    if (!opened) return std::unexpected(io::vfs_error::io);
    auto wide = component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *opened;
    return status_at_path(join_path(node.path_, *wide));
}

std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file(const directory_handle& opened,
                                                                         std::string_view name) {
    if (!opened) return std::unexpected(io::vfs_error::io);
    auto wide = component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *opened;
    auto file = open_regular_at_path(join_path(node.path_, *wide));
    if (!file) return std::unexpected(file.error());
    return std::make_unique<file_source>(std::move(*file));
}

// Files are flushed before a write-through rename. There is no separate Win32 directory fsync.
std::expected<void, io::vfs_error> flush_directory(const directory_handle&) {
    return {};
}

std::expected<void, DWORD> write_all(HANDLE file, std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
        const DWORD chunk = bytes.size() > dword_max ? static_cast<DWORD>(dword_max) : static_cast<DWORD>(bytes.size());
        DWORD written = 0;
        if (!::WriteFile(file, bytes.data(), chunk, &written, nullptr)) return std::unexpected(::GetLastError());
        if (written == 0) return std::unexpected(ERROR_WRITE_FAULT);
        bytes = bytes.subspan(static_cast<usize>(written));
    }
    return {};
}

std::expected<void, DWORD> flush_file(HANDLE file) {
    if (!::FlushFileBuffers(file)) return std::unexpected(::GetLastError());
    return {};
}

namespace {
std::expected<void, DWORD> replace_native_paths(const std::wstring& source, const std::wstring& target) {
    const auto target_status = status_at_path(target);
    if (!target_status && target_status.error() != io::vfs_error::not_found)
        return std::unexpected(target_status.error() == io::vfs_error::denied ? ERROR_ACCESS_DENIED
                                                                              : ERROR_GEN_FAILURE);
    if (target_status && target_status->directory) return std::unexpected(ERROR_ACCESS_DENIED);
    // A reparse point is not a mounted file. Detach it before publishing the replacement.
    if (target_status && target_status->reparse && !::DeleteFileW(target.c_str()))
        return std::unexpected(::GetLastError());
    if (::MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return {};
    if (!target_status || target_status->reparse) return std::unexpected(::GetLastError());
    // A target file held open with FILE_SHARE_DELETE can be replaced through ReplaceFileW.
    if (!::ReplaceFileW(target.c_str(), source.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
        return std::unexpected(::GetLastError());
    return {};
}
} // namespace

namespace detail {
std::expected<void, DWORD> replace_file_native(const std::wstring& target, const std::wstring& temporary,
                                               std::span<const std::byte> bytes) {
    struct temporary_file {
        const std::wstring& path;
        bool active = false;
        ~temporary_file() {
            if (active) static_cast<void>(::DeleteFileW(path.c_str()));
        }
    } cleanup{temporary};
    handle file(
        ::CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return std::unexpected(::GetLastError());
    cleanup.active = true;
    if (auto written = write_all(file.get(), bytes); !written) return std::unexpected(written.error());
    if (auto flushed = flush_file(file.get()); !flushed) return std::unexpected(flushed.error());
    if (!::CloseHandle(file.release())) return std::unexpected(::GetLastError());
    auto replaced = replace_native_paths(temporary, target);
    if (!replaced) return std::unexpected(replaced.error());
    cleanup.active = false;
    return {};
}
} // namespace detail

namespace {
std::wstring temporary_suffix(u64 instance, u64 sequence) {
    return L".TMP-" + std::to_wstring(static_cast<u64>(::GetCurrentProcessId())) + L"-" + std::to_wstring(instance) +
           L"-" + std::to_wstring(sequence);
}
} // namespace

std::string temporary_name(std::string_view name, u64 instance, u64 sequence) {
    const std::wstring suffix = temporary_suffix(instance, sequence);
    return std::string(name) + foundation::paths::path_to_utf8(std::filesystem::path{suffix});
}

std::wstring temporary_path(std::wstring_view path, u64 instance, u64 sequence) {
    return std::wstring(path) + temporary_suffix(instance, sequence);
}

std::expected<void, io::vfs_error> replace_file_contents(const directory_handle& parent, std::string_view name,
                                                         std::string_view temporary, std::span<const std::byte> bytes) {
    if (!parent) return std::unexpected(io::vfs_error::io);
    auto wide_name = component_name(name);
    if (!wide_name) return std::unexpected(wide_name.error());
    auto wide_temporary = component_name(temporary);
    if (!wide_temporary) return std::unexpected(wide_temporary.error());
    const auto& node = *parent;
    auto replaced =
        detail::replace_file_native(join_path(node.path_, *wide_name), join_path(node.path_, *wide_temporary), bytes);
    if (!replaced) return std::unexpected(error_of(replaced.error()));
    return {};
}

std::expected<void, io::vfs_error> remove_entry(const directory_handle& parent, std::string_view name) {
    if (!parent) return std::unexpected(io::vfs_error::io);
    auto wide = component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *parent;
    const std::wstring path = join_path(node.path_, *wide);
    if (::DeleteFileW(path.c_str())) return {};
    const DWORD error = ::GetLastError();
    if (error != ERROR_ACCESS_DENIED) return std::unexpected(error_of(error));
    auto status = status_at_path(path);
    if (!status) return std::unexpected(status.error());
    if (status->reparse && ::RemoveDirectoryW(path.c_str())) return {};
    return std::unexpected(error_of(error));
}

namespace detail {
std::expected<opened_file, io::vfs_error> open_path_file(const std::filesystem::path& path) {
    auto native = host_path(path);
    if (!native) return std::unexpected(native.error());
    return open_regular_at_path(*native);
}
} // namespace detail

} // namespace foundation::host::backend

namespace foundation::host {
namespace {
[[noreturn]] void throw_os_error(const std::filesystem::path& path, DWORD error) {
    throw std::system_error(static_cast<i32>(error), std::system_category(), foundation::paths::path_to_utf8(path));
}
} // namespace

void replace_file(const std::filesystem::path& path, std::string_view bytes) {
    const auto parent_path = path.parent_path();
    if (!parent_path.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent_path, error);
        if (error) throw std::system_error(error, foundation::paths::path_to_utf8(path));
    }
    auto native = backend::host_path(path);
    if (!native) throw_os_error(path, ERROR_ACCESS_DENIED);
    const auto instance = static_cast<u64>(::GetCurrentThreadId());
    const auto tick = static_cast<u64>(::GetTickCount64());
    for (u64 attempt = 0; attempt < 16; ++attempt) {
        const auto temporary = backend::temporary_path(*native, instance, tick + attempt);
        const auto result = backend::detail::replace_file_native(*native, temporary, std::as_bytes(std::span(bytes)));
        if (result) return;
        if (result.error() != ERROR_FILE_EXISTS && result.error() != ERROR_ALREADY_EXISTS)
            throw_os_error(path, result.error());
    }
    throw_os_error(path, ERROR_FILE_EXISTS);
}

std::expected<std::unique_ptr<io::byte_source>, io::vfs_error> open_file_source(const std::filesystem::path& path) {
    auto file = backend::detail::open_path_file(path);
    if (!file) return std::unexpected(file.error());
    return std::make_unique<backend::file_source>(std::move(*file));
}

} // namespace foundation::host
