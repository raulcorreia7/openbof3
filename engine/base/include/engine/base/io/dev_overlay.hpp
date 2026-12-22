#pragma once

// Portable dev/ overlay helpers and live highest-priority VFS handle.
// Depends strictly on engine::io and engine::primitives (no host OS headers).

#include <engine/base/io/path.hpp>
#include <engine/base/io/vfs/mount.hpp>
#include <engine/base/io/vfs/overlay.hpp>
#include <engine/base/scalars.hpp>

#include <expected>
#include <limits>
#include <memory>
#include <string>
#include <string_view>

namespace io {

inline constexpr std::string_view kDevOverlayPrefix = "dev";
inline constexpr core::i32 kDevOverlayPriority = std::numeric_limits<core::i32>::max();

// Normalizes a non-prefixed logical path and returns "dev/<normalized>".
// Rejects empty, absolute, traversal, invalid-character, and overlong paths.
[[nodiscard]] std::expected<std::string, path_error> dev_path_for(std::string_view logical_path);

// Wraps a root mount so it exposes only entries under "dev/" with that prefix stripped.
// Returns nullptr when `root` is null.
[[nodiscard]] std::shared_ptr<const mount> make_dev_overlay_mount(std::shared_ptr<const mount> root);

// Manages a single live highest-priority overlay mount attached to an io::vfs.
class DevOverlay {
public:
    bool attach(vfs& vfs_table, std::shared_ptr<const mount> overlay_mount);
    bool attach_from_root(vfs& vfs_table, std::shared_ptr<const mount> root_mount);
    bool detach(vfs& vfs_table);

    [[nodiscard]] bool active() const noexcept { return mount_id_ != 0u; }
    [[nodiscard]] vfs::mount_id mount_id() const noexcept { return mount_id_; }
    [[nodiscard]] bool is_overridden(const vfs& vfs_table, std::string_view logical_path) const;

private:
    vfs::mount_id mount_id_ = 0u;
};

} // namespace io
