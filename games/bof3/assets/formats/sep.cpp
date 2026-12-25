#include <bof3/assets/formats/sep.hpp>

#include "wire.hpp"

#include <algorithm>
#include <bit>
#include <span>
#include <utility>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr u32 kMagic = 0x53455170; // pQES
constexpr u32 kMaxMicrosecondsPerQuarter = 0xffffffu;
constexpr usize kSepReservedOffset = 4;
constexpr usize kSepHeaderBytes = 6;
constexpr usize kSeqTempoOffset = 4;
constexpr usize kSeqBeatsOffset = 7;
constexpr usize kSeqDenominatorOffset = 8;
constexpr usize kSeqSizeOffset = 9;
constexpr usize kSeqHeaderBytes = 13;
constexpr std::byte kEndMarker[]{std::byte{0xff}, std::byte{0x2f}, std::byte{}};

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid SEP package");
}

void Validate(const Sequence& seq) {
    Check(seq.ticks_per_quarter && seq.microseconds_per_quarter &&
          seq.microseconds_per_quarter <= kMaxMicrosecondsPerQuarter);
    Check(std::in_range<u32>(seq.score.size()) && seq.score.size() >= std::size(kEndMarker) &&
          std::ranges::equal(std::span{seq.score}.last(std::size(kEndMarker)), kEndMarker));
}

} // namespace

SequencePackage ParseSep(Bytes bytes) {
    Check(Read32(bytes, 0) == kMagic && Read16(bytes, kSepReservedOffset) == 0);
    bytes = bytes.subspan(kSepHeaderBytes);
    std::vector<Sequence> sequences;
    while (!bytes.empty()) {
        auto size = std::byteswap(Read32(bytes, kSeqSizeOffset));
        Check(size <= bytes.size() - kSeqHeaderBytes);
        auto score = bytes.subspan(kSeqHeaderBytes, size);
        sequences.push_back({std::byteswap(Read16(bytes, 0)),
                             std::byteswap(Read16(bytes, 2)),
                             std::byteswap(Read32(bytes, kSeqTempoOffset)) >> kBitsPerByte,
                             Octet(bytes, kSeqBeatsOffset),
                             Octet(bytes, kSeqDenominatorOffset),
                             {score.begin(), score.end()}});
        Validate(sequences.back());
        bytes = bytes.subspan(kSeqHeaderBytes + score.size());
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
        Put32(out, std::byteswap((seq.microseconds_per_quarter << kBitsPerByte) | seq.beats));
        out.push_back(std::byte{seq.denominator_power});
        Put32(out, std::byteswap(static_cast<u32>(seq.score.size())));
        Append(out, seq.score);
    }
    return out;
}

} // namespace bof3::assets::formats
