#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/mount.hpp>

#include <limits>
#include <vector>

namespace io {

enum class ReadError : core::u8 {
    OutOfRange,   // the offset lies past the end of the source
    SourceFailed, // an underlying source failed or delivered fewer bytes than its size promised
};

// Read-only bytes with a fixed size. Sources are immutable once constructed; a source that
// borrows another (slice, composite) must not outlive it.
class ByteSource {
public:
    ByteSource() = default;
    ByteSource(const ByteSource&) = delete;
    ByteSource& operator=(const ByteSource&) = delete;
    virtual ~ByteSource() = default;

    [[nodiscard]] virtual core::u64 size() const noexcept = 0;

    // Copies min(out.size(), size() - offset) bytes to the front of out and returns that count,
    // so a read is short only at the end of the source. offset == size() returns 0.
    // On error the contents of out are unspecified.
    [[nodiscard]] virtual core::Expected<core::usize, ReadError> ReadAt(core::u64 offset,
                                                                        core::MutByteSpan out) const = 0;
};

// Fills all of out or fails. A range outside the source fails before out is touched.
[[nodiscard]] core::Expected<void, ReadError> ReadExact(const ByteSource& source, core::u64 offset,
                                                        core::MutByteSpan out);

// Reads a whole file from mount into a byte vector if its size fits within max_bytes (0 = unbounded).
// When expected_size is provided, fails with VfsError::Io if the opened source size differs.
[[nodiscard]] inline core::Expected<std::vector<core::byte>, VfsError>
ReadBoundedFromMount(const Mount& mount, core::StrView canonical_path, core::usize max_bytes,
                     core::Opt<core::u64> expected_size = std::nullopt) {
    if (expected_size.has_value() && max_bytes > 0u && *expected_size > static_cast<core::u64>(max_bytes)) {
        return std::unexpected(VfsError::TooLarge);
    }
    auto opened = mount.Open(canonical_path);
    if (!opened) return std::unexpected(opened.error());
    const core::u64 file_size = (*opened)->size();
    if (expected_size.has_value() && file_size != *expected_size) {
        return std::unexpected(VfsError::Io);
    }
    if (max_bytes > 0u && file_size > static_cast<core::u64>(max_bytes)) {
        return std::unexpected(VfsError::TooLarge);
    }
    if (file_size > static_cast<core::u64>(std::numeric_limits<core::usize>::max())) {
        return std::unexpected(VfsError::TooLarge);
    }
    std::vector<core::byte> out(static_cast<core::usize>(file_size));
    if (!out.empty() && !ReadExact(**opened, 0u, core::MutByteSpan{out})) {
        return std::unexpected(VfsError::Io);
    }
    return out;
}

class MemorySource final : public ByteSource {
public:
    // Borrows bytes that must outlive the source.
    explicit MemorySource(core::ByteSpan bytes) noexcept;
    // Owns the bytes.
    explicit MemorySource(std::vector<core::byte> bytes) noexcept;

    [[nodiscard]] core::u64 size() const noexcept override;
    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset, core::MutByteSpan out) const override;

private:
    std::vector<core::byte> m_owned;
    core::ByteSpan m_bytes;
};

// A window [offset, offset + size) of a parent source. Throws std::out_of_range if the window
// does not fit inside the parent.
class SliceSource final : public ByteSource {
public:
    SliceSource(const ByteSource& parent, core::u64 offset, core::u64 size);

    [[nodiscard]] core::u64 size() const noexcept override;
    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset, core::MutByteSpan out) const override;

private:
    const ByteSource& m_parent;
    core::u64 m_offset;
    core::u64 m_size;
};

// The parts back to back, in order. Throws std::overflow_error if the total size overflows.
class CompositeSource final : public ByteSource {
public:
    explicit CompositeSource(std::vector<const ByteSource*> parts);

    [[nodiscard]] core::u64 size() const noexcept override;
    [[nodiscard]] core::Expected<core::usize, ReadError> ReadAt(core::u64 offset, core::MutByteSpan out) const override;

private:
    std::vector<const ByteSource*> m_parts;
    std::vector<core::u64> m_ends; // ends_[i] is the offset one past part i
};

} // namespace io
