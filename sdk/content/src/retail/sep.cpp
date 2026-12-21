#include <content/retail/sep.hpp>

#include "wire/wire.hpp"

#include <algorithm>
#include <bit>
#include <span>
#include <utility>

namespace content::retail {
namespace {

using namespace wire;
constexpr std::uint32_t magic = 0x53455170; // pQES
constexpr std::byte end_marker[]{std::byte{0xff}, std::byte{0x2f}, std::byte{}};

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid SEP package");
}

void validate(const Sequence& seq) {
    check(seq.ticks_per_quarter && seq.microseconds_per_quarter && seq.microseconds_per_quarter <= 0xffffff);
    check(std::in_range<std::uint32_t>(seq.score.size()) && seq.score.size() >= std::size(end_marker) &&
          std::ranges::equal(std::span{seq.score}.last(std::size(end_marker)), end_marker));
}

} // namespace

SequencePackage parse_sep(Bytes bytes) {
    check(u32(bytes, 0) == magic && u16(bytes, 4) == 0);
    bytes = bytes.subspan(6);
    std::vector<Sequence> sequences;
    while (!bytes.empty()) {
        auto size = std::byteswap(u32(bytes, 9));
        check(size <= bytes.size() - 13);
        auto score = bytes.subspan(13, size);
        sequences.push_back({std::byteswap(u16(bytes, 0)),
                             std::byteswap(u16(bytes, 2)),
                             std::byteswap(u32(bytes, 4)) >> 8,
                             octet(bytes, 7),
                             octet(bytes, 8),
                             {score.begin(), score.end()}});
        validate(sequences.back());
        bytes = bytes.subspan(13 + score.size());
    }
    check(!sequences.empty());
    return {std::move(sequences)};
}

Buffer encode_sep(const SequencePackage& package) {
    check(!package.sequences.empty());
    Buffer out;
    put32(out, magic);
    put16(out, 0);
    for (const auto& seq : package.sequences) {
        validate(seq);
        put16(out, std::byteswap(seq.id));
        put16(out, std::byteswap(seq.ticks_per_quarter));
        put32(out, std::byteswap((seq.microseconds_per_quarter << 8) | seq.beats));
        out.push_back(std::byte{seq.denominator_power});
        put32(out, std::byteswap(static_cast<std::uint32_t>(seq.score.size())));
        append(out, seq.score);
    }
    return out;
}

} // namespace content::retail
