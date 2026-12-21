#pragma once

// Trusted per-profile persistence for engine::sim::ModStateSnapshot on
// foundation::host::writable_directory. Load is bounded and validated; save atomically replaces
// the profile file. No implicit writes and no retained world state.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/mod_profile.hpp>

#include <expected>
#include <filesystem>
#include <memory>

namespace foundation::host {
class writable_directory;
}

namespace engine::client {

using namespace engine::types;
using engine::core::Str;

enum class ModProfileError : u8 {
    invalid_path,
    denied,
    too_large,
    corrupt,
    conflict,
    io,
    unsynced,
};

struct ModProfileLimits {
    u64 max_file_bytes = 64u * 1024u * 1024u;
};

// Owns the writable directory containing one profile file. The profile path is trusted: its parent
// directory is created on open, while the UTF-8 file name is canonicalized inside the virtual
// namespace.
class ModProfileStore {
public:
    // Opens the profile file path. Missing file is a normal first run, not an error.
    [[nodiscard]] static std::expected<ModProfileStore, ModProfileError> open(const std::filesystem::path& profile_file,
                                                                              ModProfileLimits limits = {});

    // Missing file yields an empty snapshot. Corrupt or oversized files yield an error and are
    // never rewritten by load.
    [[nodiscard]] std::expected<sim::ModStateSnapshot, ModProfileError> load() const;

    // Atomically replaces the file: temporary write, flush, rename, directory flush. unsynced means
    // the new file is in place but the directory flush failed; other errors leave the old file.
    [[nodiscard]] std::expected<void, ModProfileError> save(const sim::ModStateSnapshot& state);

private:
    ModProfileStore(std::shared_ptr<foundation::host::writable_directory> root, Str path,
                    ModProfileLimits limits) noexcept;

    std::shared_ptr<foundation::host::writable_directory> root_;
    Str path_;
    ModProfileLimits limits_;
};

} // namespace engine::client
