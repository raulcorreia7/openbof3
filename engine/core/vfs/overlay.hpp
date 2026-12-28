#pragma once

#include <engine/core/vfs/entry.hpp>
#include <engine/core/vfs/error.hpp>
#include <engine/core/vfs/mount.hpp>

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace io {

// Ordered overlay of mounts. The highest priority level that claims a path decides it: a file
// there hides lower files and directories of that name, a directory hides lower files, and a file
// at an ancestor hides everything below it. Two claims in one level that disagree (two files, or a
// file and a directory, or a file below another mount's file) make the path ambiguous instead of
// picking one by insertion order. Copying a vfs copies the table and shares the mounts, which gives
// a snapshot.
class Vfs {
public:
    using mount_id = core::u64;

    struct Resolution {
        mount_id mount;
        EntryInfo info;
    };

    // A file path that more than one mount holds, or whose only file is overridden from above.
    struct Overlap {
        std::string path;
        std::vector<mount_id> holders;            // mounts holding a file here, highest priority first
        std::expected<mount_id, VfsError> winner; // what resolve() picks: a mount, ambiguous, or not_found when hidden
        bool operator==(const Overlap&) const = default;
    };

    struct Slot {
        mount_id id;
        core::i64 priority; // wider than the explicit range so automatic levels cannot overflow
        std::shared_ptr<const Mount> provider;
    };

    [[nodiscard]] bool empty() const noexcept { return m_slots.empty(); }
    [[nodiscard]] std::span<const Slot> Mounts() const noexcept { return m_slots; }

    mount_id Add(std::shared_ptr<const Mount> provider, core::i32 priority);
    // Above every current mount, so a later mount wins. Automatic levels may rise past INT32_MAX.
    mount_id Add(std::shared_ptr<const Mount> provider);
    bool Remove(mount_id id);

    // The winning claim on a file or directory path; a directory may span several mounts, and
    // resolution names the highest of them.
    [[nodiscard]] std::expected<Resolution, VfsError> Resolve(std::string_view path) const;
    [[nodiscard]] std::expected<EntryInfo, VfsError> Stat(std::string_view path) const;
    // A selected file retains its winning mount across overlay changes. It pins the
    // provider, not the contents of a mutable directory. A size change fails open().
    class FileRef {
    public:
        [[nodiscard]] core::u64 size() const noexcept { return m_size; }
        [[nodiscard]] std::expected<std::unique_ptr<ByteSource>, VfsError> Open() const;

    private:
        friend class Vfs;
        FileRef(std::shared_ptr<const Mount> owner, std::string path, core::u64 size)
            : m_owner(std::move(owner)), m_path(std::move(path)), m_size(size) {}

        std::shared_ptr<const Mount> m_owner;
        std::string m_path;
        core::u64 m_size;
    };

    [[nodiscard]] std::expected<FileRef, VfsError> SelectFile(std::string_view path) const;
    // Files only; a directory is not_found. The source keeps its mount alive, so it stays valid
    // after remove() or after the vfs is destroyed.
    [[nodiscard]] std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view path) const;
    // Copies up to out.size() bytes from offset; short only at the end of the file.
    [[nodiscard]] std::expected<core::usize, VfsError> ReadRange(std::string_view path, core::u64 offset,
                                                                 std::span<std::byte> out) const;
    // The directory's children across the levels that are not hidden, with the same rules as resolve.
    // A child claimed as both a file and a directory in one level makes the listing ambiguous.
    [[nodiscard]] std::expected<std::vector<DirEntry>, VfsError> List(std::string_view directory) const;
    // Who overrides what: every overlap across all mounts, sorted by path.
    [[nodiscard]] std::expected<std::vector<Overlap>, VfsError> Overlaps() const;

private:
    struct Claim;
    std::expected<Resolution, VfsError> ResolveCanonical(const std::string& path) const;

    mount_id insert(std::shared_ptr<const Mount> provider, core::i64 priority);
    template <class Visit> std::expected<void, VfsError> ForEachLevel(const std::string& path, Visit&& visit) const;

    std::vector<Slot> m_slots; // highest priority first
    mount_id m_next_id = 1;
};

} // namespace io
