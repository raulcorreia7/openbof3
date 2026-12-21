#include "session_media.hpp"

#include <bof3/legacy/virtual_emi.hpp>
#include <bof3/types.hpp>
#include <content/retail/emi.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/source.hpp>
#include <foundation/io/vfs.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::legacy {
namespace {

using foundation::io::vfs_error;

[[nodiscard]] bool canonical_component(std::string_view name) {
    if (name.empty() || name.find('/') != std::string_view::npos) return false;
    const auto normalized = foundation::io::normalize_path(name);
    return normalized && *normalized == name;
}

[[nodiscard]] bool collect_archive_paths(const foundation::io::vfs& files, std::vector<std::string>& archives,
                                         std::string& error) {
    const auto root = files.stat("emi");
    if (!root) {
        if (root.error() == vfs_error::not_found) return true;
        error = "cannot inspect EMI overlay root 'emi': " + std::string(vfs_error_name(root.error()));
        return false;
    }
    if (!root->directory) {
        error = "EMI overlay root 'emi' must be a directory";
        return false;
    }

    std::vector<std::string> pending{"emi"};
    while (!pending.empty()) {
        const std::string directory = std::move(pending.back());
        pending.pop_back();
        const auto listed = files.list(directory);
        if (!listed) {
            error =
                "cannot list EMI overlay directory '" + directory + "': " + std::string(vfs_error_name(listed.error()));
            return false;
        }
        for (const auto& child : *listed) {
            if (!canonical_component(child.name)) {
                error = "invalid EMI overlay path component '" + child.name + "' in '" + directory + "'";
                return false;
            }
            const std::string full = directory + "/" + child.name;
            if (!child.directory) {
                error = "invalid EMI overlay path '" + full + "': expected emi/<archive>.emi/<slot>.bin";
                return false;
            }
            if (child.name.ends_with(".emi")) {
                archives.push_back(full.substr(4));
            } else {
                pending.push_back(full);
            }
        }
    }
    std::ranges::sort(archives);
    return true;
}

[[nodiscard]] bool load_session_media_impl(const bof3::SessionDisc& disc, const foundation::io::vfs& files,
                                           std::string& error) {
    error.clear();
    if (!disc.replace) {
        error = "session media replacement is unavailable";
        return false;
    }

    std::vector<std::string> archive_paths;
    if (!collect_archive_paths(files, archive_paths, error)) return false;

    std::vector<std::vector<std::byte>> payloads;
    std::vector<SessionArchive> replacements;
    replacements.reserve(archive_paths.size());
    payloads.reserve(archive_paths.size());
    auto available = disc.byte_budget;
    VirtualEmiOptions options;
    options.layout = EmiLayout::Fixed;

    for (const auto& archive_path : archive_paths) {
        if (!disc.read) {
            error = "session media reader is unavailable for '" + archive_path + "'";
            return false;
        }
        std::vector<std::byte> raw;
        std::string read_error;
        if (!disc.read(disc.source, archive_path, available, raw, read_error)) {
            error = "cannot read EMI archive '" + archive_path + "'";
            if (!read_error.empty()) error += ": " + read_error;
            return false;
        }

        if (raw.size() > available) {
            error = "EMI archive '" + archive_path + "' exceeds the staged archive size budget";
            return false;
        }
        available -= raw.size();

        content::retail::EmiArchive base;
        try {
            base = content::retail::parse_emi(raw);
        } catch (const std::exception& failure) {
            error = "invalid EMI archive '" + archive_path + "': " + failure.what();
            return false;
        }

        const usize original_physical_size = raw.size();
        std::vector<std::byte>().swap(raw);

        auto resolved = resolve_policy_virtual_emi(std::move(base), files, archive_path, options);
        if (!resolved) {
            error = "EMI archive '" + archive_path + "': " + resolved.error().message;
            return false;
        }
        options.max_total_overlay_bytes -= resolved->overlay_bytes;

        std::vector<std::byte> encoded;
        try {
            encoded = content::retail::encode_emi(resolved->archive);
        } catch (const std::exception& failure) {
            error = "cannot encode EMI archive '" + archive_path + "': " + failure.what();
            return false;
        }
        if (encoded.size() != original_physical_size) {
            error = "EMI overlay for '" + archive_path + "' changes archive size from " +
                    std::to_string(original_physical_size) + " to " + std::to_string(encoded.size());
            return false;
        }
        payloads.push_back(std::move(encoded));
        replacements.push_back({archive_path, payloads.back()});
    }

    std::string replace_error;
    if (!disc.replace(disc.source, replacements, replace_error)) {
        error = "cannot publish session media";
        if (!replace_error.empty()) error += ": " + replace_error;
        return false;
    }
    return true;
}

} // namespace

bool load_session_media(const bof3::SessionDisc& disc, const foundation::io::vfs& files, std::string& error) noexcept {
    try {
        return load_session_media_impl(disc, files, error);
    } catch (...) {
        // The session boundary must also contain allocation failures.
        try {
            error = "EMI session media load failed";
        } catch (...) {
            error.clear();
        }
        return false;
    }
}

} // namespace bof3::legacy
