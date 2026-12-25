#pragma once

// Portable dev/ overlay helpers and live highest-priority VFS handle.
// Depends strictly on engine::io and engine::primitives (no host OS headers).

#include <engine/core/scalars.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/vfs_mount.hpp>
#include <engine/core/vfs/vfs_overlay.hpp>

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
[[nodiscard]] std::expected<std::string, PathError> DevPathFor(std::string_view logical_path);

// Wraps a root mount so it exposes only entries under "dev/" with that prefix stripped.
// Returns nullptr when `root` is null.
[[nodiscard]] std::shared_ptr<const Mount> MakeDevOverlayMount(std::shared_ptr<const Mount> root);

// Manages a single live highest-priority overlay mount attached to an io::vfs.
class DevOverlay {
public:
    bool Attach(Vfs& vfs_table, std::shared_ptr<const Mount> overlay_mount);
    bool AttachFromRoot(Vfs& vfs_table, std::shared_ptr<const Mount> root_mount);
    bool Detach(Vfs& vfs_table);

    [[nodiscard]] bool Active() const noexcept { return m_mount_id != 0u; }
    [[nodiscard]] Vfs::mount_id MountId() const noexcept { return m_mount_id; }
    [[nodiscard]] bool IsOverridden(const Vfs& vfs_table, std::string_view logical_path) const;

private:
    Vfs::mount_id m_mount_id = 0u;
};

} // namespace io
