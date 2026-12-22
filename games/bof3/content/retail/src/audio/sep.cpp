#include <bof3/content/retail/sep.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <bit>
#include <span>
#include <utility>

namespace bof3::retail {
namespace {

using namespace wire;
constexpr u32 kMagic = 0x53455170; // pQES
constexpr std::byte kEndMarker[]{std::byte{0xff}, std::byte{0x2f}, std::byte{}};

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid SEP package");
}

void Validate(const Sequence& seq) {
    Check(seq.ticks_per_quarter && seq.microseconds_per_quarter && seq.microseconds_per_quarter <= 0xffffff);
    Check(std::in_range<u32>(seq.score.size()) && seq.score.size() >= std::size(kEndMarker) &&
          std::ranges::equal(std::span{seq.score}.last(std::size(kEndMarker)), kEndMarker));
}

} // namespace

SequencePackage ParseSep(Bytes bytes) {
    Check(Read32(bytes, 0) == kMagic && Read16(bytes, 4) == 0);
    bytes = bytes.subspan(6);
    std::vector<Sequence> sequences;
    while (!bytes.empty()) {
        auto size = std::byteswap(Read32(bytes, 9));
        Check(size <= bytes.size() - 13);
        auto score = bytes.subspan(13, size);
        sequences.push_back({std::byteswap(Read16(bytes, 0)),
                             std::byteswap(Read16(bytes, 2)),
                             std::byteswap(Read32(bytes, 4)) >> 8,
                             Octet(bytes, 7),
                             Octet(bytes, 8),
                             {score.begin(), score.end()}});
        Validate(sequences.back());
        bytes = bytes.subspan(13 + score.size());
    }
    Check(!sequences.empty());
    return {std::move(sequences)};
}

Buffer EncodeSep(const SequencePackage& package) {
    Check(!package.sequences.empty());
    Buffer out;
    Put32(out, kMagic);
    Put16(out, 0);
    for (const auto& seq : package.sequences) {
        Validate(seq);
        Put16(out, std::byteswap(seq.id));
        Put16(out, std::byteswap(seq.ticks_per_quarter));
        Put32(out, std::byteswap((seq.microseconds_per_quarter << 8) | seq.beats));
        out.push_back(std::byte{seq.denominator_power});
        Put32(out, std::byteswap(static_cast<u32>(seq.score.size())));
        Append(out, seq.score);
    }
    return out;
}

} // namespace bof3::retail
