#include <foundation/base/bytes.hpp>
#include <foundation/base/checked.hpp>
#include <foundation/base/hash.hpp>

#include "../check.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace {
using namespace foundation::base;

// Copy of the Reborn campaign checksum (reborn src/game/game.cpp) kept as the differential reference.
class reborn_checksum {
public:
    void add(std::uint64_t number) {
        for (int byte = 0; byte < 8; ++byte) {
            add_byte(static_cast<unsigned char>(number));
            number >>= 8;
        }
    }
    void add(std::string_view bytes) {
        add(bytes.size());
        for (const char byte : bytes) add_byte(static_cast<unsigned char>(byte));
    }
    std::uint64_t value() const { return value_; }

private:
    void add_byte(unsigned char byte) {
        value_ ^= byte;
        value_ *= 1099511628211ULL;
    }
    std::uint64_t value_ = 14695981039346656037ULL;
};

std::uint64_t base_checksum(std::uint64_t number, std::string_view text) {
    std::array<std::uint8_t, 8> word{};
    store_le(word.data(), number);
    auto hash = fnv1a64_update(fnv1a64_offset_basis, std::span<const std::uint8_t>(word));
    store_le(word.data(), static_cast<std::uint64_t>(text.size()));
    hash = fnv1a64_update(hash, std::span<const std::uint8_t>(word));
    return fnv1a64_update(hash, std::span(text));
}

template <class To>
concept castable = requires { checked_cast<To>(1); };
template <class T>
concept addable = requires(T v) { checked_add(v, v); };

void test_checked() {
    static_assert(castable<signed char> && castable<unsigned short> && castable<std::int64_t>);
    static_assert(!castable<char> && !castable<bool> && !castable<char8_t> && !castable<wchar_t>);
    static_assert(addable<std::uint16_t> && !addable<bool> && !addable<char16_t> && !addable<int>);
    CHECK(checked_cast<signed char>(-128) == static_cast<signed char>(-128) && !checked_cast<unsigned char>(256));

    constexpr auto u32_max = std::numeric_limits<std::uint32_t>::max();
    static_assert(checked_add<std::uint32_t>(u32_max - 1, 1) == u32_max);
    static_assert(!checked_add<std::uint32_t>(u32_max, 1));
    CHECK(!checked_add<std::uint64_t>(std::numeric_limits<std::uint64_t>::max(), 1));

    CHECK(checked_align_up<std::uint64_t>(0, 2048) == 0u);
    CHECK(checked_align_up<std::uint64_t>(1, 2048) == 2048u);
    CHECK(checked_align_up<std::uint64_t>(2048, 2048) == 2048u);
    CHECK(checked_align_up<std::uint32_t>(10, 3) == 12u);
    CHECK(!checked_align_up<std::uint32_t>(u32_max - 2046, 2048));
    CHECK(checked_align_up<std::uint32_t>(u32_max - 2047, 2048) == u32_max - 2047);
    CHECK(!checked_align_up<std::uint32_t>(5, 0));

    CHECK(checked_cast<std::uint32_t>(std::uint64_t{u32_max}) == u32_max);
    CHECK(!checked_cast<std::uint32_t>(std::uint64_t{u32_max} + 1));
    CHECK(!checked_cast<std::uint32_t>(-1));
    CHECK(checked_cast<std::int8_t>(-128) == std::int8_t{-128});
    CHECK(!checked_cast<std::int8_t>(128));
}

void test_bytes() {
    constexpr std::array<std::uint8_t, 9> raw{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99};
    static_assert(load_le<std::uint16_t>(raw.data()) == 0x2211);
    static_assert(load_be<std::uint16_t>(raw.data()) == 0x1122);
    static_assert(load_le<std::uint32_t>(raw.data()) == 0x44332211u);
    static_assert(load_le<std::uint64_t>(raw.data()) == 0x8877665544332211ULL);
    static_assert(load_be<std::uint32_t>(raw.data()) == 0x11223344u);

    // Unaligned offsets read the same bytes as aligned ones.
    const std::span<const std::uint8_t> view(raw);
    CHECK(read_le<std::uint32_t>(view, 1) == 0x55443322u);
    CHECK(read_le<std::uint32_t>(view, 3) == 0x77665544u);
    CHECK(read_le<std::uint64_t>(view, 1) == 0x9988776655443322ULL);

    // Short buffers and offsets past the end, including ones that would wrap size_t.
    CHECK(read_le<std::uint32_t>(view, 5) == 0x99887766u);
    CHECK(!read_le<std::uint32_t>(view, 6));
    CHECK(!read_le<std::uint8_t>(view, 9));
    CHECK(!read_le<std::uint8_t>(view, std::numeric_limits<std::size_t>::max()));
    CHECK(!read_le<std::uint16_t>(std::span<const std::uint8_t>(), 0));
    CHECK(!read_be<std::uint64_t>(view, 2));

    // std::byte and char views read identically to uint8_t.
    const std::array<std::byte, 4> as_byte{std::byte{0xfe}, std::byte{0xff}, std::byte{0x00}, std::byte{0x80}};
    CHECK(read_le<std::uint32_t>(std::span(as_byte), 0) == 0x8000fffeu);
    const std::string_view text("\xfe\xff\x00\x80", 4);
    CHECK(read_le<std::uint32_t>(std::span(text), 0) == 0x8000fffeu);

    std::array<std::byte, 6> out{};
    CHECK(write_le<std::uint32_t>(std::span(out), 1, 0xa1b2c3d4u));
    CHECK(out[0] == std::byte{0} && out[1] == std::byte{0xd4} && out[4] == std::byte{0xa1} && out[5] == std::byte{0});
    CHECK(!write_le<std::uint32_t>(std::span(out), 3, 0xffffffffu));
    CHECK(out[3] == std::byte{0xb2} && out[5] == std::byte{0});

    std::vector<std::uint8_t> appended;
    append_le<std::uint16_t>(appended, 0xbeef);
    append_le<std::uint32_t>(appended, 0x01020304u);
    CHECK((appended == std::vector<std::uint8_t>{0xef, 0xbe, 0x04, 0x03, 0x02, 0x01}));
}

void test_reader() {
    const std::array<std::uint8_t, 7> raw{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
    byte_reader reader{std::span(raw)};
    CHECK(reader.le<std::uint16_t>() == 0x0201);
    CHECK(reader.be<std::uint32_t>() == 0x03040506u);
    CHECK(reader.position() == 6 && reader.remaining() == 1);
    CHECK(!reader.le<std::uint16_t>());
    CHECK(reader.position() == 6);
    CHECK(!reader.take(2) && reader.position() == 6);
    const auto tail = reader.take(1);
    CHECK(tail && tail->size() == 1 && (*tail)[0] == std::byte{0x07} && reader.remaining() == 0);
}

void test_hash() {
    static_assert(fnv1a64(std::span<const char>()) == 0xcbf29ce484222325ULL);
    CHECK(fnv1a64(std::span(std::string_view("a"))) == 0xaf63dc4c8601ec8cULL);
    CHECK(fnv1a64(std::span(std::string_view("foobar"))) == 0x85944171f73967e8ULL);

    const std::string_view split("foobar");
    const auto head = fnv1a64(std::span(split.substr(0, 3)));
    CHECK(fnv1a64_update(head, std::span(split.substr(3))) == fnv1a64(std::span(split)));

    const std::array<std::int16_t, 3> words{0x1234, -1, 0};
    const std::array<std::uint8_t, 6> le_bytes{0x34, 0x12, 0xff, 0xff, 0x00, 0x00};
    CHECK(fnv1a64_le16(std::span<const std::int16_t>(words)) == fnv1a64(std::span(le_bytes)));

    for (const std::string_view text : {std::string_view(), std::string_view("Ryu"), std::string_view("\0\xff", 2)}) {
        reborn_checksum reference;
        reference.add(7);
        reference.add(text);
        CHECK(base_checksum(7, text) == reference.value());
    }
}
}

int main() {
    test_checked();
    test_bytes();
    test_reader();
    test_hash();
    return test::failures == 0 ? 0 : 1;
}
