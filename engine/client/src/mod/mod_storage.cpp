#include <engine/base/io/path.hpp>
#include <engine/base/io/source.hpp>
#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/writable_directory.hpp>
#include <engine/client/mod_storage.hpp>

#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace client {

using namespace core;
using core::PathToUtf8;
using io::VfsError;
using platform::WritableDirectory;

namespace {

ModProfileError MapError(VfsError error) noexcept {
    switch (error) {
    case VfsError::InvalidPath:
        return ModProfileError::InvalidPath;
    case VfsError::Denied:
        return ModProfileError::Denied;
    case VfsError::TooLarge:
        return ModProfileError::TooLarge;
    case VfsError::Corrupt:
        return ModProfileError::Corrupt;
    case VfsError::Unsynced:
        return ModProfileError::Unsynced;
    case VfsError::NotFound:
    case VfsError::Ambiguous:
    case VfsError::OutOfRange:
    case VfsError::Io:
        return ModProfileError::Io;
    }
    return ModProfileError::Io;
}

} // namespace

std::expected<ModProfileStore, ModProfileError> ModProfileStore::Open(const std::filesystem::path& profile_file,
                                                                      ModProfileLimits limits) {
    const auto canonical = io::NormalizePath(PathToUtf8(profile_file.filename()));
    if (!canonical) return std::unexpected(ModProfileError::InvalidPath);

    auto parent = profile_file.parent_path();
    if (parent.empty()) parent = ".";

    auto root = WritableDirectory::OpenRoot(parent, {.max_file_size = limits.max_file_bytes});
    if (!root) return std::unexpected(MapError(root.error()));

    return ModProfileStore(std::move(*root), *canonical, limits);
}

ModProfileStore::ModProfileStore(std::shared_ptr<WritableDirectory> root, Str path, ModProfileLimits limits) noexcept
    : m_root(std::move(root)), m_path(std::move(path)), m_limits(limits) {}

std::expected<sim::ModStateSnapshot, ModProfileError> ModProfileStore::Load() const {
    auto opened = m_root->Open(m_path);
    if (!opened) {
        if (opened.error() == VfsError::NotFound) return sim::ModStateSnapshot{};
        return std::unexpected(MapError(opened.error()));
    }

    const auto& source = **opened;
    const u64 size = source.size();
    if (size > m_limits.max_file_bytes || size > std::numeric_limits<usize>::max())
        return std::unexpected(ModProfileError::TooLarge);

    std::vector<byte> data(static_cast<usize>(size));
    if (!data.empty()) {
        const auto read = io::ReadExact(source, 0, std::span<byte>(data.data(), data.size()));
        if (!read) return std::unexpected(ModProfileError::Io);
    }

    sim::ModStateSnapshot state;
    const byte empty{0};
    const ByteSpan bytes{data.empty() ? &empty : data.data(), data.size()};
    if (!sim::DecodeModState(bytes, state)) return std::unexpected(ModProfileError::Corrupt);
    return state;
}

std::expected<void, ModProfileError> ModProfileStore::Save(const sim::ModStateSnapshot& state) {
    const std::vector<byte> bytes = sim::EncodeModState(state);
    if (static_cast<u64>(bytes.size()) > m_limits.max_file_bytes) return std::unexpected(ModProfileError::TooLarge);

    const auto replaced = m_root->Replace(m_path, std::span<const byte>(bytes.data(), bytes.size()));
    if (!replaced) return std::unexpected(MapError(replaced.error()));
    return {};
}

} // namespace client
