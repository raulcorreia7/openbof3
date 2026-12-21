#include <foundation/base/checked.hpp>
#include <foundation/io/source.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace foundation::io {

std::expected<void, read_error> read_exact(const byte_source& source, std::uint64_t offset, std::span<std::byte> out) {
    const auto size = source.size();
    if (offset > size || out.size() > size - offset) return std::unexpected(read_error::out_of_range);

    const auto count = source.read_at(offset, out);
    if (!count) return std::unexpected(count.error());
    if (*count != out.size()) return std::unexpected(read_error::source_failed);
    return {};
}

memory_source::memory_source(std::span<const std::byte> bytes) noexcept : bytes_(bytes) {}

memory_source::memory_source(std::vector<std::byte> bytes) noexcept : owned_(std::move(bytes)), bytes_(owned_) {}

std::uint64_t memory_source::size() const noexcept {
    return bytes_.size();
}

std::expected<std::size_t, read_error> memory_source::read_at(std::uint64_t offset, std::span<std::byte> out) const {
    if (offset > bytes_.size()) return std::unexpected(read_error::out_of_range);

    const auto available = bytes_.subspan(static_cast<std::size_t>(offset));
    const auto count = std::min(out.size(), available.size());
    std::ranges::copy(available.first(count), out.begin());
    return count;
}

slice_source::slice_source(const byte_source& parent, std::uint64_t offset, std::uint64_t size)
    : parent_(parent), offset_(offset), size_(size) {
    const auto end = base::checked_add(offset, size);
    if (!end || *end > parent.size()) throw std::out_of_range("slice lies outside its parent source");
}

std::uint64_t slice_source::size() const noexcept {
    return size_;
}

std::expected<std::size_t, read_error> slice_source::read_at(std::uint64_t offset, std::span<std::byte> out) const {
    if (offset > size_) return std::unexpected(read_error::out_of_range);

    const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(out.size(), size_ - offset));
    const auto count = parent_.read_at(offset_ + offset, out.first(wanted));
    if (!count || *count != wanted) return std::unexpected(read_error::source_failed);
    return wanted;
}

composite_source::composite_source(std::vector<std::reference_wrapper<const byte_source>> parts)
    : parts_(std::move(parts)) {
    ends_.reserve(parts_.size());
    std::uint64_t end = 0;
    for (const byte_source& part : parts_) {
        const auto next = base::checked_add(end, part.size());
        if (!next) throw std::overflow_error("composite source size overflows");
        end = *next;
        ends_.push_back(end);
    }
}

std::uint64_t composite_source::size() const noexcept {
    return ends_.empty() ? 0 : ends_.back();
}

std::expected<std::size_t, read_error> composite_source::read_at(std::uint64_t offset, std::span<std::byte> out) const {
    if (offset > size()) return std::unexpected(read_error::out_of_range);

    const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(out.size(), size() - offset));
    std::size_t done = 0;
    // The first part whose end lies past the offset holds the first byte; empty parts are skipped.
    auto index = static_cast<std::size_t>(std::ranges::upper_bound(ends_, offset) - ends_.begin());
    while (done < wanted) {
        const auto start = index == 0 ? 0 : ends_[index - 1];
        const auto local = offset + done - start;
        const auto chunk =
            static_cast<std::size_t>(std::min<std::uint64_t>(wanted - done, ends_[index] - start - local));
        const auto read = parts_[index].get().read_at(local, out.subspan(done, chunk));
        if (!read || *read != chunk) return std::unexpected(read_error::source_failed);
        done += chunk;
        ++index;
    }
    return done;
}

} // namespace foundation::io
