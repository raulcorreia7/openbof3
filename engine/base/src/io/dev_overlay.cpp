#include <engine/base/io/dev_overlay.hpp>

#include <utility>

namespace io {

namespace {

[[nodiscard]] std::expected<std::string, vfs_error> prefix_dev_path(std::string_view relative, bool allow_empty) {
    if (relative.empty()) {
        if (allow_empty) return std::string(kDevOverlayPrefix);
        return std::unexpected(vfs_error::invalid_path);
    }
    const core::usize total = kDevOverlayPrefix.size() + 1u + relative.size();
    if (total > max_path_size) return std::unexpected(vfs_error::invalid_path);
    std::string full;
    full.reserve(total);
    full.append(kDevOverlayPrefix);
    full.push_back('/');
    full.append(relative);
    return full;
}

class DevOverlayMount final : public mount {
public:
    explicit DevOverlayMount(std::shared_ptr<const mount> root) noexcept : root_(std::move(root)) {}

    [[nodiscard]] std::expected<entry_info, vfs_error> stat(std::string_view path) const override {
        if (path.empty()) {
            const auto info = root_->stat(kDevOverlayPrefix);
            if (!info) return std::unexpected(info.error());
            if (!info->directory) return std::unexpected(vfs_error::not_found);
            return entry_info{0u, true};
        }
        const auto prefixed = prefix_dev_path(path, false);
        if (!prefixed) return std::unexpected(prefixed.error());
        return root_->stat(*prefixed);
    }

    [[nodiscard]] std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const override {
        if (path.empty()) return std::unexpected(vfs_error::not_found);
        const auto prefixed = prefix_dev_path(path, false);
        if (!prefixed) return std::unexpected(prefixed.error());
        return root_->open(*prefixed);
    }

    [[nodiscard]] std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const override {
        const auto prefixed = prefix_dev_path(directory, true);
        if (!prefixed) return std::unexpected(prefixed.error());
        return root_->list(*prefixed);
    }

private:
    std::shared_ptr<const mount> root_;
};

} // namespace

std::expected<std::string, path_error> dev_path_for(std::string_view logical_path) {
    const auto normalized = normalize_path(logical_path);
    if (!normalized) return std::unexpected(normalized.error());
    const core::usize total = kDevOverlayPrefix.size() + 1u + normalized->size();
    if (total > max_path_size) return std::unexpected(path_error::too_long);
    std::string out;
    out.reserve(total);
    out.append(kDevOverlayPrefix);
    out.push_back('/');
    out.append(*normalized);
    return out;
}

std::shared_ptr<const mount> make_dev_overlay_mount(std::shared_ptr<const mount> root) {
    if (!root) return nullptr;
    return std::make_shared<DevOverlayMount>(std::move(root));
}

bool DevOverlay::attach(vfs& vfs_table, std::shared_ptr<const mount> overlay_mount) {
    detach(vfs_table);
    if (!overlay_mount) return false;
    mount_id_ = vfs_table.add(std::move(overlay_mount), kDevOverlayPriority);
    return true;
}

bool DevOverlay::attach_from_root(vfs& vfs_table, std::shared_ptr<const mount> root_mount) {
    return attach(vfs_table, make_dev_overlay_mount(std::move(root_mount)));
}

bool DevOverlay::detach(vfs& vfs_table) {
    if (mount_id_ == 0u) return false;
    const bool removed = vfs_table.remove(mount_id_);
    mount_id_ = 0u;
    return removed;
}

bool DevOverlay::is_overridden(const vfs& vfs_table, std::string_view logical_path) const {
    if (!active()) return false;
    const auto resolved = vfs_table.resolve(logical_path);
    return resolved.has_value() && resolved->mount == mount_id_;
}

} // namespace io
