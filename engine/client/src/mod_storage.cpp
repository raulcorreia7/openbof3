#include <engine/client/mod_storage.hpp>
#include <foundation/host/writable_directory.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/source.hpp>
#include <foundation/paths/utf8.hpp>

#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace engine::client {

using namespace engine::types;
using foundation::host::writable_directory;
using foundation::io::vfs_error;
using foundation::paths::path_to_utf8;

namespace {

ModProfileError map_error(vfs_error error) noexcept {
    switch (error) {
    case vfs_error::invalid_path:
        return ModProfileError::invalid_path;
    case vfs_error::denied:
        return ModProfileError::denied;
    case vfs_error::too_large:
        return ModProfileError::too_large;
    case vfs_error::corrupt:
        return ModProfileError::corrupt;
    case vfs_error::unsynced:
        return ModProfileError::unsynced;
    case vfs_error::not_found:
    case vfs_error::ambiguous:
    case vfs_error::out_of_range:
    case vfs_error::io:
        return ModProfileError::io;
    }
    return ModProfileError::io;
}

} // namespace

std::expected<ModProfileStore, ModProfileError> ModProfileStore::open(const std::filesystem::path& profile_file,
                                                                      ModProfileLimits limits) {
    const auto canonical = foundation::io::normalize_path(path_to_utf8(profile_file.filename()));
    if (!canonical) return std::unexpected(ModProfileError::invalid_path);

    auto parent = profile_file.parent_path();
    if (parent.empty()) parent = ".";

    auto root = writable_directory::open_root(parent, {.max_file_size = limits.max_file_bytes});
    if (!root) return std::unexpected(map_error(root.error()));

    return ModProfileStore(std::move(*root), *canonical, limits);
}

ModProfileStore::ModProfileStore(std::shared_ptr<writable_directory> root, Str path, ModProfileLimits limits) noexcept
    : root_(std::move(root)), path_(std::move(path)), limits_(limits) {}

std::expected<sim::ModStateSnapshot, ModProfileError> ModProfileStore::load() const {
    auto opened = root_->open(path_);
    if (!opened) {
        if (opened.error() == vfs_error::not_found) return sim::ModStateSnapshot{};
        return std::unexpected(map_error(opened.error()));
    }

    const auto& source = **opened;
    const u64 size = source.size();
    if (size > limits_.max_file_bytes || size > std::numeric_limits<usize>::max())
        return std::unexpected(ModProfileError::too_large);

    std::vector<byte> data(static_cast<usize>(size));
    if (!data.empty()) {
        const auto read = foundation::io::read_exact(source, 0, std::span<byte>(data.data(), data.size()));
        if (!read) return std::unexpected(ModProfileError::io);
    }

    sim::ModStateSnapshot state;
    const byte empty{0};
    const ByteSpan bytes{data.empty() ? &empty : data.data(), data.size()};
    if (!sim::decode_mod_state(bytes, state)) return std::unexpected(ModProfileError::corrupt);
    return state;
}

std::expected<void, ModProfileError> ModProfileStore::save(const sim::ModStateSnapshot& state) {
    const std::vector<byte> bytes = sim::encode_mod_state(state);
    if (static_cast<u64>(bytes.size()) > limits_.max_file_bytes) return std::unexpected(ModProfileError::too_large);

    const auto replaced = root_->replace(path_, std::span<const byte>(bytes.data(), bytes.size()));
    if (!replaced) return std::unexpected(map_error(replaced.error()));
    return {};
}

} // namespace engine::client
