#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace io;
using namespace core;

std::vector<std::byte> Sequence(usize count, unsigned first) {
    std::vector<std::byte> bytes(count);
    for (usize i = 0; i < count; ++i) bytes[i] = static_cast<std::byte>(first + i);
    return bytes;
}

bool StartsWith(std::span<const std::byte> bytes, unsigned first, usize count) {
    for (usize i = 0; i < count; ++i)
        if (bytes[i] != static_cast<std::byte>(first + i)) return false;
    return true;
}

// Promises more bytes than it delivers, like a file truncated underneath its reader.
class ShortSource final : public ByteSource {
public:
    explicit ShortSource(u64 promised, usize delivered, bool fail = false)
        : m_promised(promised), m_delivered(delivered), m_fail(fail) {}
    u64 size() const noexcept override { return m_promised; }
    std::expected<usize, ReadError> ReadAt(u64, std::span<std::byte> out) const override {
        if (m_fail) return std::unexpected(ReadError::SourceFailed);
        const auto count = std::min(out.size(), m_delivered);
        for (usize i = 0; i < count; ++i) out[i] = std::byte{0xee};
        return count;
    }

private:
    u64 m_promised;
    usize m_delivered;
    bool m_fail;
};

void TestMemory() {
    const auto bytes = Sequence(10, 0);
    const MemorySource borrowed{std::span<const std::byte>(bytes)};
    const MemorySource owned{Sequence(10, 0)};
    for (const ByteSource* source :
         {static_cast<const ByteSource*>(&borrowed), static_cast<const ByteSource*>(&owned)}) {
        std::array<std::byte, 4> out{};
        CHECK(source->size() == 10);
        CHECK((source->ReadAt(3, out) == 4u && StartsWith(out, 3, 4)));
        CHECK((source->ReadAt(8, out) == 2u && StartsWith(out, 8, 2) && out[2] == std::byte{5}));
        CHECK(source->ReadAt(10, out) == 0u);
        CHECK(source->ReadAt(11, out) == std::unexpected(ReadError::OutOfRange));
        CHECK(source->ReadAt(std::numeric_limits<u64>::max(), out) == std::unexpected(ReadError::OutOfRange));
        CHECK(source->ReadAt(0, std::span<std::byte>()) == 0u);
    }
    const MemorySource empty{std::vector<std::byte>()};
    std::array<std::byte, 1> out{};
    CHECK((empty.size() == 0 && empty.ReadAt(0, out) == 0u));
}

void TestReadExact() {
    const MemorySource source{Sequence(6, 0x10)};
    std::array<std::byte, 4> out{};
    out.fill(std::byte{0xaa});
    CHECK((ReadExact(source, 2, out).has_value() && StartsWith(out, 0x12, 4)));

    out.fill(std::byte{0xaa});
    CHECK(ReadExact(source, 3, out) == std::unexpected(ReadError::OutOfRange));
    CHECK((out[0] == std::byte{0xaa} && out[3] == std::byte{0xaa}));
    CHECK(ReadExact(source, 7, std::span<std::byte>()) == std::unexpected(ReadError::OutOfRange));
    CHECK(ReadExact(source, 6, std::span<std::byte>()).has_value());

    const ShortSource truncated{8, 3};
    CHECK(ReadExact(truncated, 0, out) == std::unexpected(ReadError::SourceFailed));
    const ShortSource failing{8, 0, true};
    CHECK(ReadExact(failing, 0, out) == std::unexpected(ReadError::SourceFailed));
}

void TestSlice() {
    const MemorySource parent{Sequence(16, 0)};
    const SliceSource slice{parent, 4, 8};
    std::array<std::byte, 6> out{};
    CHECK(slice.size() == 8);
    CHECK((slice.ReadAt(0, out) == 6u && StartsWith(out, 4, 6)));
    CHECK((slice.ReadAt(5, out) == 3u && StartsWith(out, 9, 3)));
    CHECK(slice.ReadAt(8, out) == 0u);
    CHECK(slice.ReadAt(9, out) == std::unexpected(ReadError::OutOfRange));

    const SliceSource nested{slice, 2, 3};
    CHECK((nested.ReadAt(0, out) == 3u && StartsWith(out, 6, 3)));
    const SliceSource whole{parent, 0, 16};
    const SliceSource at_end{parent, 16, 0};
    CHECK((whole.size() == 16 && at_end.ReadAt(0, out) == 0u));

    bool threw = false;
    try {
        SliceSource{parent, 9, 8};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        SliceSource{parent, std::numeric_limits<u64>::max(), 2};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    const ShortSource truncated{8, 2};
    const SliceSource over_truncated{truncated, 0, 8};
    CHECK(over_truncated.ReadAt(0, out) == std::unexpected(ReadError::SourceFailed));
}

void TestComposite() {
    const MemorySource a{Sequence(3, 0)};
    const MemorySource none{std::vector<std::byte>()};
    const MemorySource b{Sequence(4, 3)};
    const MemorySource c{Sequence(2, 7)};
    const CompositeSource joined{{a, none, b, none, c}};
    CHECK(joined.size() == 9);

    std::array<std::byte, 9> out{};
    CHECK((joined.ReadAt(0, out) == 9u && StartsWith(out, 0, 9)));
    CHECK((joined.ReadAt(2, std::span(out).first(2)) == 2u && StartsWith(out, 2, 2)));
    CHECK((joined.ReadAt(3, std::span(out).first(4)) == 4u && StartsWith(out, 3, 4)));
    CHECK((joined.ReadAt(6, out) == 3u && StartsWith(out, 6, 3)));
    CHECK((joined.ReadAt(8, out) == 1u && StartsWith(out, 8, 1)));
    CHECK(joined.ReadAt(9, out) == 0u);
    CHECK(joined.ReadAt(10, out) == std::unexpected(ReadError::OutOfRange));
    CHECK((ReadExact(joined, 1, std::span(out).first(7)).has_value() && StartsWith(out, 1, 7)));

    const SliceSource middle{joined, 2, 5};
    CHECK((middle.ReadAt(0, out) == 5u && StartsWith(out, 2, 5)));

    const CompositeSource empty{{}};
    CHECK((empty.size() == 0 && empty.ReadAt(0, out) == 0u));
    const CompositeSource only_empty{{none, none}};
    CHECK((only_empty.size() == 0 && only_empty.ReadAt(0, out) == 0u));

    const ShortSource truncated{4, 1};
    const CompositeSource with_truncated{{a, truncated, c}};
    CHECK(with_truncated.ReadAt(0, std::span(out).first(3)) == 3u);
    CHECK(with_truncated.ReadAt(2, std::span(out).first(3)) == std::unexpected(ReadError::SourceFailed));

    const ShortSource huge{std::numeric_limits<u64>::max(), 0};
    bool threw = false;
    try {
        CompositeSource{{a, huge}};
    } catch (const std::overflow_error&) {
        threw = true;
    }
    CHECK(threw);
}
} // namespace

TEST_CASE("foundation_io_source") {

    TestMemory();
    TestReadExact();
    TestSlice();
    TestComposite();
}
