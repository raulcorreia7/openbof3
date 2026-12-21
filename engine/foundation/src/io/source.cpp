#include <foundation/base/checked.hpp>
#include <foundation/io/source.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

using namespace foundation::scalars;

namespace foundation::io {

std::expected<void, read_error> read_exact(const byte_source& source, u64 offset, std::span<std::byte> out) {
    const auto size = source.size();
    if (offset > size || out.size() > size - offset) return std::unexpected(read_error::out_of_range);

    const auto count = source.read_at(offset, out);
    if (!count) return std::unexpected(count.error());
    if (*count != out.size()) return std::unexpected(read_error::source_failed);
    return {};
}

memory_source::memory_source(std::span<const std::byte> bytes) noexcept : bytes_(bytes) {}

memory_source::memory_source(std::vector<std::byte> bytes) noexcept : owned_(std::move(bytes)), bytes_(owned_) {}

u64 memory_source::size() const noexcept {
    return bytes_.size();
}

std::expected<usize, read_error> memory_source::read_at(u64 offset, std::span<std::byte> out) const {
    if (offset > bytes_.size()) return std::unexpected(read_error::out_of_range);

    const auto available = bytes_.subspan(static_cast<usize>(offset));
    const auto count = std::min(out.size(), available.size());
    std::ranges::copy(available.first(count), out.begin());
    return count;
}

slice_source::slice_source(const byte_source& parent, u64 offset, u64 size)
    : parent_(parent), offset_(offset), size_(size) {
    const auto end = base::checked_add(offset, size);
    if (!end || *end > parent.size()) throw std::out_of_range("slice lies outside its parent source");
}

u64 slice_source::size() const noexcept {
    return size_;
}

std::expected<usize, read_error> slice_source::read_at(u64 offset, std::span<std::byte> out) const {
    if (offset > size_) return std::unexpected(read_error::out_of_range);

    const auto wanted = static_cast<usize>(std::min<u64>(out.size(), size_ - offset));
    const auto count = parent_.read_at(offset_ + offset, out.first(wanted));
    if (!count || *count != wanted) return std::unexpected(read_error::source_failed);
    return wanted;
}

composite_source::composite_source(std::vector<std::reference_wrapper<const byte_source>> parts)
    : parts_(std::move(parts)) {
    ends_.reserve(parts_.size());
    u64 end = 0;
    for (const byte_source& part : parts_) {
        const auto next = base::checked_add(end, part.size());
        if (!next) throw std::overflow_error("composite source size overflows");
        end = *next;
        ends_.push_back(end);
    }
}

u64 composite_source::size() const noexcept {
    return ends_.empty() ? 0 : ends_.back();
}

std::expected<usize, read_error> composite_source::read_at(u64 offset, std::span<std::byte> out) const {
    if (offset > size()) return std::unexpected(read_error::out_of_range);

    const auto wanted = static_cast<usize>(std::min<u64>(out.size(), size() - offset));
    usize done = 0;
    // The first part whose end lies past the offset holds the first byte; empty parts are skipped.
    auto index = static_cast<usize>(std::ranges::upper_bound(ends_, offset) - ends_.begin());
    while (done < wanted) {
        const auto start = index == 0 ? 0 : ends_[index - 1];
        const auto local = offset + done - start;
        const auto chunk = static_cast<usize>(std::min<u64>(wanted - done, ends_[index] - start - local));
        const auto read = parts_[index].get().read_at(local, out.subspan(done, chunk));
        if (!read || *read != chunk) return std::unexpected(read_error::source_failed);
        done += chunk;
        ++index;
    }
    return done;
}

} // namespace foundation::io
