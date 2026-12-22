#include <bof3/content/retail/vab.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace bof3::retail {
namespace {

using namespace wire;
constexpr u32 kVabMagic = 0x56414270u; // pBAV
constexpr u32 kVabVersion = 7u;
constexpr usize kVabHeaderPrefixBytes = 32u;
constexpr usize kVabProgramCount = 128u;
constexpr usize kVabProgramBytes = 16u;
constexpr usize kVabTonesPerProgram = 16u;
constexpr usize kVabToneBytes = 32u;
constexpr usize kVabSampleTableEntries = 256u;
constexpr usize kVabSampleTableBytes = kVabSampleTableEntries * sizeof(u16);
constexpr usize kVabToneTableOffset = kVabHeaderPrefixBytes + kVabProgramCount * kVabProgramBytes;
constexpr usize kVabToneBlockBytes = kVabTonesPerProgram * kVabToneBytes;
constexpr usize kVabSampleSizeScale = 8u;
constexpr usize kVabAdpcmFrameBytes = 16u;
constexpr u8 kVabMaxAdpcmFilter = 4u;
constexpr u8 kVabMaxAdpcmShift = 12u;
constexpr u8 kVabMaxAdpcmFlags = 7u;
constexpr u8 kVabFilterShiftMask = 0x0Fu;
constexpr u32 kVabFilterShiftBits = 4u;
constexpr usize HeaderSize(usize programs) {
    return kVabToneTableOffset + programs * kVabToneBlockBytes + kVabSampleTableBytes;
}

void Check(bool valid) {
    if (!valid) throw std::runtime_error("invalid VAB bank");
}

usize Validate(const VabHeader& header) {
    usize block = 0;
    usize tones = 0;
    for (usize i = 0; i < header.programs.size(); ++i) {
        auto count = header.programs[i].tones;
        if (!count) continue;
        Check(block < header.blocks.size() && count <= kVabTonesPerProgram);
        for (u32 j = 0; j < count; ++j) Check(header.blocks[block][j].program == i);
        tones += count;
        ++block;
    }
    Check(block == header.blocks.size() && tones == header.tone_count);
    Check(header.sample_count < header.sample_sizes.size() && !header.sample_sizes[0]);
    usize size = 0;
    for (u32 i = 1; i <= header.sample_count; ++i) {
        Check(header.sample_sizes[i] % 2 == 0);
        size += header.sample_sizes[i] * kVabSampleSizeScale;
    }
    Check(HeaderSize(block) + size == header.bank_bytes);
    return size;
}

void Validate(const VabBody& body) {
    for (const auto& frame : body.frames)
        Check((frame.filter_shift >> kVabFilterShiftBits) <= kVabMaxAdpcmFilter &&
              (frame.filter_shift & kVabFilterShiftMask) <= kVabMaxAdpcmShift && frame.flags <= kVabMaxAdpcmFlags);
}

template <usize N> std::array<std::byte, N> Field(Bytes bytes, usize offset) {
    std::array<std::byte, N> result;
    std::copy_n(bytes.begin() + offset, N, result.begin());
    return result;
}

} // namespace

VabHeader ParseVabHeader(Bytes bytes) {
    Check(Read32(bytes, 0) == kVabMagic && Read32(bytes, 4) == kVabVersion);
    auto count = Read16(bytes, 18);
    Check(count <= kVabProgramCount && bytes.size() == HeaderSize(count));
    std::array<VabProgram, kVabProgramCount> programs;
    usize at = kVabHeaderPrefixBytes;
    for (auto& program : programs) {
        program = {Octet(bytes, at),     Octet(bytes, at + 1), Octet(bytes, at + 2),
                   Octet(bytes, at + 3), Octet(bytes, at + 4), Field<11>(bytes, at + 5)};
        at += kVabProgramBytes;
    }
    std::vector<std::array<VabTone, kVabTonesPerProgram>> blocks(count);
    for (auto& block : blocks) {
        for (auto& tone : block) {
            auto b = bytes.subspan(at, kVabToneBytes);
            tone = {Octet(b, 0),   Octet(b, 1),   Octet(b, 2),   Octet(b, 3),    Octet(b, 4),
                    Octet(b, 5),   Octet(b, 6),   Octet(b, 7),   Field<8>(b, 8), Read16(b, 16),
                    Read16(b, 18), Read16(b, 20), Read16(b, 22), Field<8>(b, 24)};
            at += kVabToneBytes;
        }
    }
    std::array<u16, kVabSampleTableEntries> sizes;
    for (auto& size : sizes) {
        size = Read16(bytes, at);
        at += 2;
    }
    VabHeader header{Read32(bytes, 8),
                     Read32(bytes, 12),
                     Read16(bytes, 16),
                     Read16(bytes, 20),
                     Read16(bytes, 22),
                     Octet(bytes, 24),
                     Octet(bytes, 25),
                     Field<6>(bytes, 26),
                     programs,
                     std::move(blocks),
                     sizes};
    Validate(header);
    return header;
}

Buffer EncodeVabHeader(const VabHeader& header) {
    Validate(header);
    Buffer out;
    out.reserve(HeaderSize(header.blocks.size()));
    for (auto word : {kVabMagic, kVabVersion, header.id, header.bank_bytes}) Put32(out, word);
    Put16(out, header.reserved);
    Put16(out, static_cast<u16>(header.blocks.size()));
    Put16(out, header.tone_count);
    Put16(out, header.sample_count);
    out.push_back(std::byte{header.volume});
    out.push_back(std::byte{header.pan});
    Append(out, header.attributes);
    for (const auto& p : header.programs) {
        for (auto b : {p.tones, p.volume, p.priority, p.mode, p.pan}) out.push_back(std::byte{b});
        Append(out, p.attributes);
    }
    for (const auto& block : header.blocks) {
        for (const auto& t : block) {
            for (auto b : {t.priority, t.mode, t.volume, t.pan, t.center, t.shift, t.low, t.high})
                out.push_back(std::byte{b});
            Append(out, t.modulation);
            for (auto word : {t.adsr1, t.adsr2, t.program, t.sample}) Put16(out, word);
            Append(out, t.reserved);
        }
    }
    for (auto size : header.sample_sizes) Put16(out, size);
    return out;
}

VabBody ParseVabBody(Bytes bytes) {
    static_assert(sizeof(AdpcmFrame) == kVabAdpcmFrameBytes);
    Check(bytes.size() % kVabAdpcmFrameBytes == 0);
    std::vector<AdpcmFrame> frames(bytes.size() / kVabAdpcmFrameBytes);
    if (!bytes.empty()) std::memcpy(frames.data(), bytes.data(), bytes.size());
    VabBody body{std::move(frames)};
    Validate(body);
    return body;
}

Buffer EncodeVabBody(const VabBody& body) {
    Validate(body);
    auto bytes = std::as_bytes(std::span(body.frames));
    return {bytes.begin(), bytes.end()};
}

void ValidateBank(const VabHeader& header, const VabBody& body) {
    Check(Validate(header) == body.frames.size() * sizeof(AdpcmFrame));
    Validate(body);
}

} // namespace bof3::retail
