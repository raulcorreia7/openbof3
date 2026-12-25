#pragma once

// Trusted per-profile persistence for sim::ModStateSnapshot on
// platform::writable_directory. Load is bounded and validated; save atomically replaces
// the profile file. No implicit writes and no retained world state.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/mod_profile.hpp>

#include <expected>
#include <filesystem>
#include <memory>

namespace platform {
class WritableDirectory;
}

namespace client {

using core::Str;
using core::u64;
using core::u8;

enum class ModProfileError : u8 {
    InvalidPath,
    Denied,
    TooLarge,
    Corrupt,
    Conflict,
    Io,
    Unsynced,
};

inline constexpr u64 kDefaultMaxModProfileBytes = 64u * 1024u * 1024u;

struct ModProfileLimits {
    u64 max_file_bytes = kDefaultMaxModProfileBytes;
};

// Owns the writable directory containing one profile file. The profile path is trusted: its parent
// directory is created on open, while the UTF-8 file name is canonicalized inside the virtual
// namespace.
class ModProfileStore {
public:
    // Opens the profile file path. Missing file is a normal first run, not an error.
    [[nodiscard]] static std::expected<ModProfileStore, ModProfileError> Open(const std::filesystem::path& profile_file,
                                                                              ModProfileLimits limits = {});

    // Missing file yields an empty snapshot. Corrupt or oversized files yield an error and are
    // never rewritten by load.
    [[nodiscard]] std::expected<sim::ModStateSnapshot, ModProfileError> Load() const;

    // Atomically replaces the file: temporary write, flush, rename, directory flush. unsynced means
    // the new file is in place but the directory flush failed; other errors leave the old file.
    [[nodiscard]] std::expected<void, ModProfileError> Save(const sim::ModStateSnapshot& state);

private:
    ModProfileStore(std::shared_ptr<platform::WritableDirectory> root, Str path, ModProfileLimits limits) noexcept;

    std::shared_ptr<platform::WritableDirectory> m_root;
    Str m_path;
    ModProfileLimits m_limits;
};

} // namespace client
