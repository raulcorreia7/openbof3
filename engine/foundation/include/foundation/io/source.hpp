#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <span>
#include <vector>

namespace foundation::io {

enum class read_error : scalars::u8 {
    out_of_range,  // the offset lies past the end of the source
    source_failed, // an underlying source failed or delivered fewer bytes than its size promised
};

// Read-only bytes with a fixed size. Sources are immutable once constructed; a source that
// borrows another (slice, composite) must not outlive it.
class byte_source {
public:
    byte_source() = default;
    byte_source(const byte_source&) = delete;
    byte_source& operator=(const byte_source&) = delete;
    virtual ~byte_source() = default;

    [[nodiscard]] virtual scalars::u64 size() const noexcept = 0;

    // Copies min(out.size(), size() - offset) bytes to the front of out and returns that count,
    // so a read is short only at the end of the source. offset == size() returns 0.
    // On error the contents of out are unspecified.
    [[nodiscard]] virtual std::expected<scalars::usize, read_error> read_at(scalars::u64 offset,
                                                                            std::span<std::byte> out) const = 0;
};

// Fills all of out or fails. A range outside the source fails before out is touched.
[[nodiscard]] std::expected<void, read_error> read_exact(const byte_source& source, scalars::u64 offset,
                                                         std::span<std::byte> out);

class memory_source final : public byte_source {
public:
    // Borrows bytes that must outlive the source.
    explicit memory_source(std::span<const std::byte> bytes) noexcept;
    // Owns the bytes.
    explicit memory_source(std::vector<std::byte> bytes) noexcept;

    [[nodiscard]] scalars::u64 size() const noexcept override;
    [[nodiscard]] std::expected<scalars::usize, read_error> read_at(scalars::u64 offset,
                                                                    std::span<std::byte> out) const override;

private:
    std::vector<std::byte> owned_;
    std::span<const std::byte> bytes_;
};

// A window [offset, offset + size) of a parent source. Throws std::out_of_range if the window
// does not fit inside the parent.
class slice_source final : public byte_source {
public:
    slice_source(const byte_source& parent, scalars::u64 offset, scalars::u64 size);

    [[nodiscard]] scalars::u64 size() const noexcept override;
    [[nodiscard]] std::expected<scalars::usize, read_error> read_at(scalars::u64 offset,
                                                                    std::span<std::byte> out) const override;

private:
    const byte_source& parent_;
    scalars::u64 offset_;
    scalars::u64 size_;
};

// The parts back to back, in order. Throws std::overflow_error if the total size overflows.
class composite_source final : public byte_source {
public:
    explicit composite_source(std::vector<std::reference_wrapper<const byte_source>> parts);

    [[nodiscard]] scalars::u64 size() const noexcept override;
    [[nodiscard]] std::expected<scalars::usize, read_error> read_at(scalars::u64 offset,
                                                                    std::span<std::byte> out) const override;

private:
    std::vector<std::reference_wrapper<const byte_source>> parts_;
    std::vector<scalars::u64> ends_; // ends_[i] is the offset one past part i
};

} // namespace foundation::io
