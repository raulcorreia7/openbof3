#pragma once

#include <bof3/importer/disc_source.hpp>
#include <engine/base/io/vfs.hpp>

#include <expected>
#include <memory>

namespace bof3::importer {

// Read-only io::mount over an already-opened DiscSource. The source's file list is
// indexed once at construction; file contents are read through the source on open(), never through
// the host filesystem directly. The returned mount keeps the source alive.
[[nodiscard]] std::expected<std::shared_ptr<const io::mount>, io::vfs_error>
make_disc_mount(const std::shared_ptr<const DiscSource>& reader);

} // namespace bof3::importer
