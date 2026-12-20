#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <foundation/io/vfs.hpp>

#include <expected>
#include <memory>

namespace bof3::legacy {

// Read-only foundation::io::mount over an already-opened DiscCueReader. The reader's file list is
// indexed once at construction; file contents are read through the reader on open(), never through
// the host filesystem directly. The returned mount keeps the reader alive.
[[nodiscard]] std::expected<std::shared_ptr<const foundation::io::mount>, foundation::io::vfs_error>
make_disc_mount(std::shared_ptr<const DiscCueReader> reader);

} // namespace bof3::legacy
