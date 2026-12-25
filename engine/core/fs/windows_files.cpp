#include "windows_internal.hpp"

#include <algorithm>
#include <memory>
#include <system_error>

using namespace core;

namespace platform::backend {

namespace {

constexpr u64 kLowDwordMask = 0xffffffffull;
constexpr u32 kDwordBitWidth = 32u;
constexpr u64 kMaxReplaceAttempts = 16u;

class file_source final : public io::ByteSource {
public:
    explicit file_source(opened_file file) : file_(std::move(file)) {}

    [[nodiscard]] u64 size() const noexcept override { return file_.size; }

    [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 offset, std::span<std::byte> out) const override {
        if (offset > file_.size) return std::unexpected(io::ReadError::OutOfRange);
        const auto wanted = static_cast<usize>(std::min<u64>(out.size(), file_.size - offset));
        usize count = 0;
        while (count < wanted) {
            const u64 remaining = wanted - count;
            const DWORD chunk = remaining > dword_max ? static_cast<DWORD>(dword_max) : static_cast<DWORD>(remaining);
            const u64 position = offset + count;
            OVERLAPPED overlapped{};
            overlapped.Offset = static_cast<DWORD>(position & kLowDwordMask);
            overlapped.OffsetHigh = static_cast<DWORD>((position >> kDwordBitWidth) & kLowDwordMask);
            DWORD received = 0;
            // Explicit offsets keep parallel reads on one handle independent and leave its file position alone.
            if (!::ReadFile(file_.file.get(), out.data() + count, chunk, &received, &overlapped))
                return std::unexpected(io::ReadError::SourceFailed);
            // A file that shrank after it was opened cannot keep the size it promised.
            if (received == 0) return std::unexpected(io::ReadError::SourceFailed);
            count += static_cast<usize>(received);
        }
        return count;
    }

private:
    opened_file file_;
};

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

std::expected<void, DWORD> replace_native_paths(const std::wstring& source, const std::wstring& target) {
    const auto target_status = detail::status_at_path(target);
    if (!target_status && target_status.error() != io::VfsError::NotFound)
        return std::unexpected(target_status.error() == io::VfsError::Denied ? ERROR_ACCESS_DENIED : ERROR_GEN_FAILURE);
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

std::wstring temporary_suffix(u64 instance, u64 sequence) {
    return L".TMP-" + std::to_wstring(static_cast<u64>(::GetCurrentProcessId())) + L"-" + std::to_wstring(instance) +
           L"-" + std::to_wstring(sequence);
}

} // namespace

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFile(const directory_handle& opened,
                                                                      std::string_view name) {
    if (!opened) return std::unexpected(io::VfsError::Io);
    auto wide = detail::component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *opened;
    auto file = detail::open_regular_at_path(detail::join_path(node.path_, *wide));
    if (!file) return std::unexpected(file.error());
    return std::make_unique<file_source>(std::move(*file));
}

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenRelative(const directory_handle& root,
                                                                          std::string_view path) {
    const PathParts parts = Split(path);
    auto parent = OpenDirectory(root, parts.parent, false);
    if (!parent) return std::unexpected(parent.error());
    return OpenFile(*parent, parts.name);
}

} // namespace platform::backend

namespace platform::backend::detail {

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

std::expected<opened_file, io::VfsError> open_path_file(const std::filesystem::path& path) {
    auto native = host_path(path);
    if (!native) return std::unexpected(native.error());
    return open_regular_at_path(*native);
}

} // namespace platform::backend::detail

namespace platform::backend {

std::string TemporaryName(std::string_view name, u64 instance, u64 sequence) {
    const std::wstring suffix = temporary_suffix(instance, sequence);
    return std::string(name) + core::PathToUtf8(std::filesystem::path{suffix});
}

std::wstring temporary_path(std::wstring_view path, u64 instance, u64 sequence) {
    return std::wstring(path) + temporary_suffix(instance, sequence);
}

std::expected<void, io::VfsError> ReplaceFileContents(const directory_handle& parent, std::string_view name,
                                                      std::string_view temporary, std::span<const std::byte> bytes) {
    if (!parent) return std::unexpected(io::VfsError::Io);
    auto wide_name = detail::component_name(name);
    if (!wide_name) return std::unexpected(wide_name.error());
    auto wide_temporary = detail::component_name(temporary);
    if (!wide_temporary) return std::unexpected(wide_temporary.error());
    const auto& node = *parent;
    auto replaced = detail::replace_file_native(detail::join_path(node.path_, *wide_name),
                                                detail::join_path(node.path_, *wide_temporary), bytes);
    if (!replaced) return std::unexpected(error_of(replaced.error()));
    return {};
}

std::expected<void, io::VfsError> RemoveEntry(const directory_handle& parent, std::string_view name) {
    if (!parent) return std::unexpected(io::VfsError::Io);
    auto wide = detail::component_name(name);
    if (!wide) return std::unexpected(wide.error());
    const auto& node = *parent;
    const std::wstring path = detail::join_path(node.path_, *wide);
    if (::DeleteFileW(path.c_str())) return {};
    const DWORD error = ::GetLastError();
    if (error != ERROR_ACCESS_DENIED) return std::unexpected(error_of(error));
    auto status = detail::status_at_path(path);
    if (!status) return std::unexpected(status.error());
    if (status->reparse && ::RemoveDirectoryW(path.c_str())) return {};
    return std::unexpected(error_of(error));
}

} // namespace platform::backend

namespace platform {

namespace {

[[noreturn]] void throw_os_error(const std::filesystem::path& path, DWORD error) {
    throw std::system_error(static_cast<i32>(error), std::system_category(), core::PathToUtf8(path));
}

} // namespace

void ReplaceFile(const std::filesystem::path& path, std::string_view bytes) {
    const auto parent_path = path.parent_path();
    if (!parent_path.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent_path, error);
        if (error) throw std::system_error(error, core::PathToUtf8(path));
    }
    auto native = backend::detail::host_path(path);
    if (!native) throw_os_error(path, ERROR_ACCESS_DENIED);
    const auto instance = static_cast<u64>(::GetCurrentThreadId());
    const auto tick = static_cast<u64>(::GetTickCount64());
    for (u64 attempt = 0; attempt < kMaxReplaceAttempts; ++attempt) {
        const auto temporary = backend::temporary_path(*native, instance, tick + attempt);
        const auto result = backend::detail::replace_file_native(*native, temporary, std::as_bytes(std::span(bytes)));
        if (result) return;
        if (result.error() != ERROR_FILE_EXISTS && result.error() != ERROR_ALREADY_EXISTS)
            throw_os_error(path, result.error());
    }
    throw_os_error(path, ERROR_FILE_EXISTS);
}

std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> OpenFileSource(const std::filesystem::path& path) {
    auto file = backend::detail::open_path_file(path);
    if (!file) return std::unexpected(file.error());
    return std::make_unique<backend::file_source>(std::move(*file));
}

} // namespace platform
