#pragma once

#include <foundation/base/scalars.hpp>
#include <foundation/io/source.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace foundation::io {

enum class vfs_error : scalars::u8 {
    invalid_path, // the path failed normalize_path or normalize_directory
    not_found,
    ambiguous,    // two mounts of the same priority, or two names in one mount, claim the same path
    out_of_range, // a read offset lies past the end of the file
    denied,       // the mount refused access, for example a symlink leaving its root
    corrupt,      // the mount's backing data is malformed
    too_large,    // the entry exceeds a mount limit
    io,           // the backing source failed
    unsynced,     // a write is visible, but flushing it to storage failed; it may not survive power loss
};

[[nodiscard]] constexpr std::string_view vfs_error_name(vfs_error error) noexcept {
    switch (error) {
    case vfs_error::invalid_path:
        return "invalid path";
    case vfs_error::not_found:
        return "not found";
    case vfs_error::ambiguous:
        return "ambiguous";
    case vfs_error::out_of_range:
        return "out of range";
    case vfs_error::denied:
        return "denied";
    case vfs_error::corrupt:
        return "corrupt";
    case vfs_error::too_large:
        return "too large";
    case vfs_error::io:
        return "io error";
    case vfs_error::unsynced:
        return "unsynced";
    }
    return "unknown";
}

struct entry_info {
    scalars::u64 size = 0; // 0 for a directory
    bool directory = false;
};

struct dir_entry {
    std::string name; // one component, canonical
    bool directory = false;
    auto operator<=>(const dir_entry&) const = default;
};

// One read-only provider in the mount table. Paths given to a mount are already canonical
// (normalize_path or normalize_directory output, "" for the root). Errors other than not_found
// stop resolution: they are never treated as an absent file.
class mount {
public:
    mount() = default;
    mount(const mount&) = delete;
    mount& operator=(const mount&) = delete;
    virtual ~mount() = default;

    // A file, or a directory that holds at least one file.
    [[nodiscard]] virtual std::expected<entry_info, vfs_error> stat(std::string_view path) const = 0;
    // Files only. The source may borrow from the mount; the mount must outlive it.
    [[nodiscard]] virtual std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view path) const = 0;
    // Immediate children of a directory, sorted by name.
    [[nodiscard]] virtual std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view directory) const = 0;

    // Canonical paths of all descendant files, sorted by full path.
    [[nodiscard]] std::expected<std::vector<std::string>, vfs_error> list_files(std::string_view directory = {}) const;
};

struct named_bytes {
    std::string path;
    std::vector<std::byte> bytes;
};

// Files held in memory. Fails with invalid_path for a bad name and ambiguous for two names with one
// canonical form, or a name that is both a file and a directory.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error> make_memory_mount(std::vector<named_bytes> files);

struct named_range {
    std::string path;
    scalars::u64 offset = 0;
    scalars::u64 size = 0;
};

// Files that are ranges of one borrowed source, such as entries of an archive already in memory.
// The same name rules as make_memory_mount; a range outside the source fails with corrupt.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error> make_slice_mount(const byte_source& backing,
                                                                                      std::vector<named_range> files);

struct path_alias {
    std::string logical;
    std::string canonical;
    auto operator<=>(const path_alias&) const = default;
};

// Wraps a mount with validated logical -> canonical aliases. Exact paths in provider resolve before
// aliases, and aliases target entries within provider so overriding one path in a higher layer never
// affects siblings sharing canonical bytes. Fails with invalid_path for bad names, ambiguous for
// duplicate logical names or file/directory conflicts, and corrupt for cycles or invalid targets.
[[nodiscard]] std::expected<std::shared_ptr<const mount>, vfs_error>
make_aliased_mount(std::shared_ptr<const mount> provider, std::vector<path_alias> aliases);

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

// Reads unmodified bytes into one string. Reject a directory, a file larger
// than the caller's budget, or a size change between lookup and open.
[[nodiscard]] std::expected<std::string, vfs_error> read_text(const mount& files, std::string_view path,
                                                              scalars::usize max_bytes);
[[nodiscard]] std::expected<std::string, vfs_error> read_text(const vfs& files, std::string_view path,
                                                              scalars::usize max_bytes);

} // namespace foundation::io
