#pragma once

#include <foundation/io/vfs/entry.hpp>
#include <foundation/io/vfs/error.hpp>
#include <foundation/io/vfs/mount.hpp>

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace foundation::io {

// Ordered overlay of mounts. The highest priority level that claims a path decides it: a file
// there hides lower files and directories of that name, a directory hides lower files, and a file
// at an ancestor hides everything below it. Two claims in one level that disagree (two files, or a
// file and a directory, or a file below another mount's file) make the path ambiguous instead of
// picking one by insertion order. Copying a vfs copies the table and shares the mounts, which gives
// a snapshot.
class vfs {
public:
    using mount_id = scalars::u64;

    struct resolution {
        mount_id mount;
        entry_info info;
    };

    // A file path that more than one mount holds, or whose only file is overridden from above.
    struct overlap {
        std::string path;
        std::vector<mount_id> holders;             // mounts holding a file here, highest priority first
        std::expected<mount_id, vfs_error> winner; // what resolve() picks: a mount, ambiguous, or not_found when hidden
        bool operator==(const overlap&) const = default;
    };

    [[nodiscard]] bool empty() const noexcept { return slots_.empty(); }

    mount_id add(std::shared_ptr<const mount> provider, scalars::i32 priority);
    // Above every current mount, so a later mount wins. Automatic levels may rise past INT32_MAX.
    mount_id add(std::shared_ptr<const mount> provider);
    bool remove(mount_id id);

    // The winning claim on a file or directory path; a directory may span several mounts, and
    // resolution names the highest of them.
    [[nodiscard]] std::expected<resolution, vfs_error> resolve(std::string_view path) const;
    [[nodiscard]] std::expected<entry_info, vfs_error> stat(std::string_view path) const;
    // A selected file retains its winning mount across overlay changes. It pins the
    // provider, not the contents of a mutable directory. A size change fails open().
    class file_ref {
    public:
        [[nodiscard]] scalars::u64 size() const noexcept { return size_; }
        [[nodiscard]] std::expected<std::unique_ptr<byte_source>, vfs_error> open() const;

    private:
        friend class vfs;
        file_ref(std::shared_ptr<const mount> owner, std::string path, scalars::u64 size)
            : owner_(std::move(owner)), path_(std::move(path)), size_(size) {}

        std::shared_ptr<const mount> owner_;
        std::string path_;
        scalars::u64 size_;
    };

    [[nodiscard]] std::expected<file_ref, vfs_error> select_file(std::string_view path) const;
    // Files only; a directory is not_found. The source keeps its mount alive, so it stays valid
    // after remove() or after the vfs is destroyed.
    [[nodiscard]] std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const;
    // Copies up to out.size() bytes from offset; short only at the end of the file.
    [[nodiscard]] std::expected<scalars::usize, vfs_error> read_range(std::string_view path, scalars::u64 offset,
                                                                      std::span<std::byte> out) const;
    // The directory's children across the levels that are not hidden, with the same rules as resolve.
    // A child claimed as both a file and a directory in one level makes the listing ambiguous.
    [[nodiscard]] std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const;
    // Who overrides what: every overlap across all mounts, sorted by path.
    [[nodiscard]] std::expected<std::vector<overlap>, vfs_error> overlaps() const;

private:
    struct slot {
        mount_id id;
        scalars::i64 priority; // wider than the explicit range so automatic levels cannot overflow
        std::shared_ptr<const mount> provider;
    };
    struct claim;
    std::expected<resolution, vfs_error> resolve_canonical(const std::string& path) const;

    mount_id insert(std::shared_ptr<const mount> provider, scalars::i64 priority);
    template <class Visit> std::expected<void, vfs_error> for_each_level(const std::string& path, Visit&& visit) const;

    std::vector<slot> slots_; // highest priority first
    mount_id next_id_ = 1;
};

} // namespace foundation::io
