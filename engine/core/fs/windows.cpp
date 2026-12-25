#include "windows_internal.hpp"

#include <memory>
#include <system_error>

using namespace core;

namespace platform::backend {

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

io::VfsError error_of(unsigned long error) noexcept {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
        return io::VfsError::not_found;
    case ERROR_ACCESS_DENIED:
    case ERROR_PRIVILEGE_NOT_HELD:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_DIRECTORY:
    case ERROR_CANT_ACCESS_FILE:
    case ERROR_CANT_RESOLVE_FILENAME:
    case ERROR_NO_UNICODE_TRANSLATION:
        return io::VfsError::denied;
    default:
        return io::VfsError::io;
    }
}

namespace {
using io::VfsError;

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

constexpr usize kDrivePathMinLen = 7u, kDriveLetterIndex = 4u, kDriveColonIndex = 5u, kDriveSlashIndex = 6u;
constexpr usize kInitialFinalPathChars = 512u;
constexpr i32 kMaxPathAttempts = 4;
constexpr u32 kDwordBitWidth = 32u;

// Device and native object namespaces bypass normal path resolution and are never regular files.
bool is_device_namespace(std::wstring_view path) {
    if (path.starts_with(L"\\\\.\\") || path.starts_with(L"\\??\\")) return true;
    if (!path.starts_with(L"\\\\?\\")) return false;
    if (starts_with_ascii_case_insensitive(path, L"\\\\?\\UNC\\")) return false;
    const bool drive_path = path.size() >= kDrivePathMinLen && is_ascii_letter(path[kDriveLetterIndex]) &&
                            path[kDriveColonIndex] == L':' &&
                            (path[kDriveSlashIndex] == L'\\' || path[kDriveSlashIndex] == L'/');
    return !drive_path;
}

std::expected<std::wstring, VfsError> final_path_of(HANDLE file) {
    const DWORD flags = FILE_NAME_NORMALIZED;
    std::wstring out(kInitialFinalPathChars, L'\0');
    for (i32 attempt = 0; attempt < kMaxPathAttempts; ++attempt) {
        const DWORD length = ::GetFinalPathNameByHandleW(file, out.data(), static_cast<DWORD>(out.size()), flags);
        if (length == 0) return std::unexpected(error_of(::GetLastError()));
        if (static_cast<usize>(length) < out.size()) {
            out.resize(static_cast<usize>(length));
            return out;
        }
        out.resize(static_cast<usize>(length));
    }
    return std::unexpected(VfsError::io);
}

std::expected<directory_handle, VfsError> open_child(const directory_handle& parent, std::wstring_view name,
                                                     bool create) {
    const std::wstring child_path = detail::join_path(parent->path_, name);
    for (i32 attempt = 0; attempt < kMaxPathAttempts; ++attempt) {
        handle opened(::CreateFileW(child_path.c_str(), directory_access, directory_share, nullptr, OPEN_EXISTING,
                                    directory_flags, nullptr));
        if (opened) {
            auto status = detail::status_of_handle(opened.get());
            if (!status) return std::unexpected(status.error());
            if (status->reparse) return std::unexpected(VfsError::denied);
            if (!status->directory) return std::unexpected(create ? VfsError::denied : VfsError::not_found);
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
    return std::unexpected(VfsError::denied);
}

bool is_dot_name(const wchar_t* name) {
    return name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'));
}

std::expected<void, VfsError> visit_entry(const directory_node& node, const WIN32_FIND_DATAW& data,
                                          const entry_visitor& visit) {
    std::string name;
    try {
        name = core::PathToUtf8(std::filesystem::path{std::wstring(data.cFileName)});
    } catch (...) {
        return std::unexpected(VfsError::io);
    }
    const std::wstring entry_path = detail::join_path(node.path_, data.cFileName);
    auto status = detail::status_at_path(entry_path);
    if (!status) {
        if (status.error() == VfsError::not_found) return {};
        return std::unexpected(status.error());
    }
    return visit(name, *status);
}

} // namespace

} // namespace platform::backend

namespace platform::backend::detail {

std::expected<std::wstring, io::VfsError> host_path(const std::filesystem::path& path) {
    std::wstring native = path.native();
    if (native.contains(L'\0') || is_device_namespace(native)) return std::unexpected(io::VfsError::denied);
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

std::expected<std::wstring, io::VfsError> component_name(std::string_view text) {
    if (text.empty()) return std::unexpected(io::VfsError::not_found);
    if (text == "." || text == "..") return std::unexpected(io::VfsError::denied);
    if (text.find_first_of("\\/:") != std::string_view::npos) return std::unexpected(io::VfsError::denied);
    auto path = core::PathFromUtf8(text);
    if (path.empty()) return std::unexpected(io::VfsError::denied);
    return path.native();
}

std::expected<entry_status, io::VfsError> status_of_handle(HANDLE file) {
    if (::GetFileType(file) != FILE_TYPE_DISK) return std::unexpected(io::VfsError::denied);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(file, &info)) return std::unexpected(error_of(::GetLastError()));
    entry_status status;
    status.reparse = (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    status.directory = !status.reparse && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const bool device = (info.dwFileAttributes & FILE_ATTRIBUTE_DEVICE) != 0;
    status.regular = !status.reparse && !status.directory && !device;
    if (status.regular)
        status.size = (static_cast<u64>(info.nFileSizeHigh) << kDwordBitWidth) | static_cast<u64>(info.nFileSizeLow);
    return status;
}

std::expected<entry_status, io::VfsError> status_at_path(const std::wstring& path) {
    handle opened(::CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, file_share, nullptr, OPEN_EXISTING, directory_flags,
                                nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    return status_of_handle(opened.get());
}

std::expected<opened_file, io::VfsError> open_regular_at_path(const std::wstring& path) {
    handle opened(::CreateFileW(path.c_str(), GENERIC_READ | FILE_READ_ATTRIBUTES, file_share, nullptr, OPEN_EXISTING,
                                directory_flags, nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    auto status = status_of_handle(opened.get());
    if (!status) return std::unexpected(status.error());
    if (status->reparse || !status->regular) return std::unexpected(io::VfsError::denied);
    return opened_file{std::move(opened), status->size};
}

} // namespace platform::backend::detail

namespace platform::backend {

std::expected<directory_handle, io::VfsError> open_root(const std::filesystem::path& path, root_access access) {
    if (access == root_access::write) {
        std::error_code error;
        std::filesystem::create_directories(path, error);
        if (error) return std::unexpected(error_of(static_cast<DWORD>(error.value())));
    }
    auto native = detail::host_path(path);
    if (!native) return std::unexpected(native.error());
    handle opened(::CreateFileW(native->c_str(), directory_access, directory_share, nullptr, OPEN_EXISTING,
                                access == root_access::write ? directory_flags : FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!opened) return std::unexpected(error_of(::GetLastError()));
    auto status = detail::status_of_handle(opened.get());
    if (!status) return std::unexpected(status.error());
    if (!status->directory) return std::unexpected(io::VfsError::denied);
    auto path_on_disk = final_path_of(opened.get());
    if (!path_on_disk) return std::unexpected(path_on_disk.error());
    return std::make_shared<directory_node>(std::move(opened), std::move(*path_on_disk), nullptr);
}

std::expected<directory_handle, io::VfsError> open_directory(const directory_handle& root, std::string_view relative,
                                                             bool create) {
    if (!root) return std::unexpected(io::VfsError::io);
    auto current = root;
    if (relative.empty()) return current;

    usize start = 0;
    for (;;) {
        const auto slash = relative.find('/', start);
        const auto end = slash == std::string_view::npos ? relative.size() : slash;
        auto name = detail::component_name(relative.substr(start, end - start));
        if (!name) return std::unexpected(name.error());
        auto child = open_child(current, *name, create);
        if (!child) return std::unexpected(child.error());
        current = std::move(*child);
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return current;
}

std::expected<void, io::VfsError> for_each_entry(const directory_handle& opened, const entry_visitor& visit) {
    if (!opened) return std::unexpected(io::VfsError::io);
    const auto& node = *opened;
    const std::wstring pattern = detail::join_path(node.path_, L"*");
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

std::expected<entry_status, io::VfsError> stat_entry(const directory_handle& opened, std::string_view name) {
    if (!opened) return std::unexpected(io::VfsError::io);
    auto wide = detail::component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *opened;
    return detail::status_at_path(detail::join_path(node.path_, *wide));
}

// Files are flushed before a write-through rename. There is no separate Win32 directory fsync.
std::expected<void, io::VfsError> flush_directory(const directory_handle&) {
    return {};
}

} // namespace platform::backend
