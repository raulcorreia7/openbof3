#include <foundation/io/source.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace foundation::io;

std::vector<std::byte> sequence(std::size_t count, unsigned first) {
    std::vector<std::byte> bytes(count);
    for (std::size_t i = 0; i < count; ++i) bytes[i] = static_cast<std::byte>(first + i);
    return bytes;
}

bool starts_with(std::span<const std::byte> bytes, unsigned first, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i)
        if (bytes[i] != static_cast<std::byte>(first + i)) return false;
    return true;
}

// Promises more bytes than it delivers, like a file truncated underneath its reader.
class short_source final : public byte_source {
public:
    explicit short_source(std::uint64_t promised, std::size_t delivered, bool fail = false)
        : promised_(promised), delivered_(delivered), fail_(fail) {}
    std::uint64_t size() const noexcept override { return promised_; }
    std::expected<std::size_t, read_error> read_at(std::uint64_t, std::span<std::byte> out) const override {
        if (fail_) return std::unexpected(read_error::source_failed);
        const auto count = std::min(out.size(), delivered_);
        for (std::size_t i = 0; i < count; ++i) out[i] = std::byte{0xee};
        return count;
    }

private:
    std::uint64_t promised_;
    std::size_t delivered_;
    bool fail_;
};

void test_memory() {
    const auto bytes = sequence(10, 0);
    const memory_source borrowed{std::span<const std::byte>(bytes)};
    const memory_source owned{sequence(10, 0)};
    for (const byte_source* source :
         {static_cast<const byte_source*>(&borrowed), static_cast<const byte_source*>(&owned)}) {
        std::array<std::byte, 4> out{};
        CHECK(source->size() == 10);
        CHECK((source->read_at(3, out) == 4u && starts_with(out, 3, 4)));
        CHECK((source->read_at(8, out) == 2u && starts_with(out, 8, 2) && out[2] == std::byte{5}));
        CHECK(source->read_at(10, out) == 0u);
        CHECK(source->read_at(11, out) == std::unexpected(read_error::out_of_range));
        CHECK(source->read_at(std::numeric_limits<std::uint64_t>::max(), out) ==
              std::unexpected(read_error::out_of_range));
        CHECK(source->read_at(0, std::span<std::byte>()) == 0u);
    }
    const memory_source empty{std::vector<std::byte>()};
    std::array<std::byte, 1> out{};
    CHECK((empty.size() == 0 && empty.read_at(0, out) == 0u));
}

void test_read_exact() {
    const memory_source source{sequence(6, 0x10)};
    std::array<std::byte, 4> out{};
    out.fill(std::byte{0xaa});
    CHECK((read_exact(source, 2, out).has_value() && starts_with(out, 0x12, 4)));

    out.fill(std::byte{0xaa});
    CHECK(read_exact(source, 3, out) == std::unexpected(read_error::out_of_range));
    CHECK((out[0] == std::byte{0xaa} && out[3] == std::byte{0xaa}));
    CHECK(read_exact(source, 7, std::span<std::byte>()) == std::unexpected(read_error::out_of_range));
    CHECK(read_exact(source, 6, std::span<std::byte>()).has_value());

    const short_source truncated{8, 3};
    CHECK(read_exact(truncated, 0, out) == std::unexpected(read_error::source_failed));
    const short_source failing{8, 0, true};
    CHECK(read_exact(failing, 0, out) == std::unexpected(read_error::source_failed));
}

void test_slice() {
    const memory_source parent{sequence(16, 0)};
    const slice_source slice{parent, 4, 8};
    std::array<std::byte, 6> out{};
    CHECK(slice.size() == 8);
    CHECK((slice.read_at(0, out) == 6u && starts_with(out, 4, 6)));
    CHECK((slice.read_at(5, out) == 3u && starts_with(out, 9, 3)));
    CHECK(slice.read_at(8, out) == 0u);
    CHECK(slice.read_at(9, out) == std::unexpected(read_error::out_of_range));

    const slice_source nested{slice, 2, 3};
    CHECK((nested.read_at(0, out) == 3u && starts_with(out, 6, 3)));
    const slice_source whole{parent, 0, 16};
    const slice_source at_end{parent, 16, 0};
    CHECK((whole.size() == 16 && at_end.read_at(0, out) == 0u));

    bool threw = false;
    try {
        slice_source{parent, 9, 8};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        slice_source{parent, std::numeric_limits<std::uint64_t>::max(), 2};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    const short_source truncated{8, 2};
    const slice_source over_truncated{truncated, 0, 8};
    CHECK(over_truncated.read_at(0, out) == std::unexpected(read_error::source_failed));
}

void test_composite() {
    const memory_source a{sequence(3, 0)};
    const memory_source none{std::vector<std::byte>()};
    const memory_source b{sequence(4, 3)};
    const memory_source c{sequence(2, 7)};
    const composite_source joined{{a, none, b, none, c}};
    CHECK(joined.size() == 9);

    std::array<std::byte, 9> out{};
    CHECK((joined.read_at(0, out) == 9u && starts_with(out, 0, 9)));
    CHECK((joined.read_at(2, std::span(out).first(2)) == 2u && starts_with(out, 2, 2)));
    CHECK((joined.read_at(3, std::span(out).first(4)) == 4u && starts_with(out, 3, 4)));
    CHECK((joined.read_at(6, out) == 3u && starts_with(out, 6, 3)));
    CHECK((joined.read_at(8, out) == 1u && starts_with(out, 8, 1)));
    CHECK(joined.read_at(9, out) == 0u);
    CHECK(joined.read_at(10, out) == std::unexpected(read_error::out_of_range));
    CHECK((read_exact(joined, 1, std::span(out).first(7)).has_value() && starts_with(out, 1, 7)));

    const slice_source middle{joined, 2, 5};
    CHECK((middle.read_at(0, out) == 5u && starts_with(out, 2, 5)));

    const composite_source empty{{}};
    CHECK((empty.size() == 0 && empty.read_at(0, out) == 0u));
    const composite_source only_empty{{none, none}};
    CHECK((only_empty.size() == 0 && only_empty.read_at(0, out) == 0u));

    const short_source truncated{4, 1};
    const composite_source with_truncated{{a, truncated, c}};
    CHECK(with_truncated.read_at(0, std::span(out).first(3)) == 3u);
    CHECK(with_truncated.read_at(2, std::span(out).first(3)) == std::unexpected(read_error::source_failed));

    const short_source huge{std::numeric_limits<std::uint64_t>::max(), 0};
    bool threw = false;
    try {
        composite_source{{a, huge}};
    } catch (const std::overflow_error&) {
        threw = true;
    }
    CHECK(threw);
}
} // namespace

TEST_CASE("foundation_io_source") {

    test_memory();
    test_read_exact();
    test_slice();
    test_composite();
}
