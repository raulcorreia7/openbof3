#include <engine/core/checked.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <stdexcept>
#include <utility>

using namespace core;

namespace io {

std::expected<void, ReadError> ReadExact(const ByteSource& source, u64 offset, std::span<std::byte> out) {
    const auto size = source.size();
    if (offset > size || out.size() > size - offset) return std::unexpected(ReadError::OutOfRange);

    const auto count = source.ReadAt(offset, out);
    if (!count) return std::unexpected(count.error());
    if (*count != out.size()) return std::unexpected(ReadError::SourceFailed);
    return {};
}

MemorySource::MemorySource(std::span<const std::byte> bytes) noexcept : m_bytes(bytes) {}

MemorySource::MemorySource(std::vector<std::byte> bytes) noexcept : m_owned(std::move(bytes)), m_bytes(m_owned) {}

u64 MemorySource::size() const noexcept {
    return m_bytes.size();
}

std::expected<usize, ReadError> MemorySource::ReadAt(u64 offset, std::span<std::byte> out) const {
    if (offset > m_bytes.size()) return std::unexpected(ReadError::OutOfRange);

    const auto available = m_bytes.subspan(static_cast<usize>(offset));
    const auto count = std::min(out.size(), available.size());
    std::ranges::copy(available.first(count), out.begin());
    return count;
}

SliceSource::SliceSource(const ByteSource& parent, u64 offset, u64 size)
    : m_parent(parent), m_offset(offset), m_size(size) {
    const auto end = core::CheckedAdd(offset, size);
    if (!end || *end > parent.size()) throw std::out_of_range("slice lies outside its parent source");
}

u64 SliceSource::size() const noexcept {
    return m_size;
}

std::expected<usize, ReadError> SliceSource::ReadAt(u64 offset, std::span<std::byte> out) const {
    if (offset > m_size) return std::unexpected(ReadError::OutOfRange);

    const auto wanted = static_cast<usize>(std::min<u64>(out.size(), m_size - offset));
    const auto count = m_parent.ReadAt(m_offset + offset, out.first(wanted));
    if (!count || *count != wanted) return std::unexpected(ReadError::SourceFailed);
    return wanted;
}

CompositeSource::CompositeSource(std::vector<std::reference_wrapper<const ByteSource>> parts)
    : m_parts(std::move(parts)) {
    m_ends.reserve(m_parts.size());
    u64 end = 0;
    for (const ByteSource& part : m_parts) {
        const auto next = core::CheckedAdd(end, part.size());
        if (!next) throw std::overflow_error("composite source size overflows");
        end = *next;
        m_ends.push_back(end);
    }
}

u64 CompositeSource::size() const noexcept {
    return m_ends.empty() ? 0 : m_ends.back();
}

std::expected<usize, ReadError> CompositeSource::ReadAt(u64 offset, std::span<std::byte> out) const {
    if (offset > size()) return std::unexpected(ReadError::OutOfRange);

    const auto wanted = static_cast<usize>(std::min<u64>(out.size(), size() - offset));
    usize done = 0;
    // The first part whose end lies past the offset holds the first byte; empty parts are skipped.
    auto index = static_cast<usize>(std::ranges::upper_bound(m_ends, offset) - m_ends.begin());
    while (done < wanted) {
        const auto start = index == 0 ? 0 : m_ends[index - 1];
        const auto local = offset + done - start;
        const auto chunk = static_cast<usize>(std::min<u64>(wanted - done, m_ends[index] - start - local));
        const auto read = m_parts[index].get().ReadAt(local, out.subspan(done, chunk));
        if (!read || *read != chunk) return std::unexpected(ReadError::SourceFailed);
        done += chunk;
        ++index;
    }
    return done;
}

} // namespace io
