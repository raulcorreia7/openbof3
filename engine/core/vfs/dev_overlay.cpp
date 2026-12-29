#include <engine/core/vfs/dev_overlay.hpp>
#include <engine/core/vfs/source.hpp>

#include <utility>

namespace io {

namespace {

[[nodiscard]] core::Expected<core::Str, VfsError> PrefixDevPath(core::StrView relative, bool allow_empty) {
    if (relative.empty()) {
        if (allow_empty) return core::Str(kDevOverlayPrefix);
        return std::unexpected(VfsError::InvalidPath);
    }
    const core::usize total = kDevOverlayPrefix.size() + 1u + relative.size();
    if (total > kMaxPathSize) return std::unexpected(VfsError::InvalidPath);
    core::Str full;
    full.reserve(total);
    full.append(kDevOverlayPrefix);
    full.push_back('/');
    full.append(relative);
    return full;
}

class DevOverlayMount final : public Mount {
public:
    explicit DevOverlayMount(std::shared_ptr<const Mount> root) noexcept : m_root(std::move(root)) {}

    [[nodiscard]] core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override {
        if (path.empty()) {
            const auto info = m_root->Stat(kDevOverlayPrefix);
            if (!info) return std::unexpected(info.error());
            if (!info->directory) return std::unexpected(VfsError::NotFound);
            return EntryInfo{0u, true};
        }
        const auto prefixed = PrefixDevPath(path, false);
        if (!prefixed) return std::unexpected(prefixed.error());
        return m_root->Stat(*prefixed);
    }

    [[nodiscard]] core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override {
        if (path.empty()) return std::unexpected(VfsError::NotFound);
        const auto prefixed = PrefixDevPath(path, false);
        if (!prefixed) return std::unexpected(prefixed.error());
        return m_root->Open(*prefixed);
    }

    [[nodiscard]] core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override {
        const auto prefixed = PrefixDevPath(directory, true);
        if (!prefixed) return std::unexpected(prefixed.error());
        return m_root->List(*prefixed);
    }

private:
    std::shared_ptr<const Mount> m_root;
};

} // namespace

core::Expected<core::Str, PathError> DevPathFor(core::StrView logical_path) {
    const auto normalized = NormalizePath(logical_path);
    if (!normalized) return std::unexpected(normalized.error());
    const core::usize total = kDevOverlayPrefix.size() + 1u + normalized->size();
    if (total > kMaxPathSize) return std::unexpected(PathError::TooLong);
    core::Str out;
    out.reserve(total);
    out.append(kDevOverlayPrefix);
    out.push_back('/');
    out.append(*normalized);
    return out;
}

std::shared_ptr<const Mount> MakeDevOverlayMount(std::shared_ptr<const Mount> root) {
    if (!root) return nullptr;
    return std::make_shared<DevOverlayMount>(std::move(root));
}

bool DevOverlay::Attach(Vfs& vfs_table, std::shared_ptr<const Mount> overlay_mount) {
    Detach(vfs_table);
    if (!overlay_mount) return false;
    m_mount_id = vfs_table.Add(std::move(overlay_mount), kDevOverlayPriority);
    return true;
}

bool DevOverlay::AttachFromRoot(Vfs& vfs_table, std::shared_ptr<const Mount> root_mount) {
    return Attach(vfs_table, MakeDevOverlayMount(std::move(root_mount)));
}

bool DevOverlay::Detach(Vfs& vfs_table) {
    if (m_mount_id == 0u) return false;
    const bool removed = vfs_table.Remove(m_mount_id);
    m_mount_id = 0u;
    return removed;
}

bool DevOverlay::IsOverridden(const Vfs& vfs_table, core::StrView logical_path) const {
    if (!Active()) return false;
    const auto resolved = vfs_table.Resolve(logical_path);
    return resolved.has_value() && resolved->mount == m_mount_id;
}

} // namespace io
