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
constexpr usize header_size(usize programs) {
    return kVabToneTableOffset + programs * kVabToneBlockBytes + kVabSampleTableBytes;
}

void check(bool valid) {
    if (!valid) throw std::runtime_error("invalid VAB bank");
}

usize validate(const VabHeader& header) {
    usize block = 0;
    usize tones = 0;
    for (usize i = 0; i < header.programs.size(); ++i) {
        auto count = header.programs[i].tones;
        if (!count) continue;
        check(block < header.blocks.size() && count <= kVabTonesPerProgram);
        for (u32 j = 0; j < count; ++j) check(header.blocks[block][j].program == i);
        tones += count;
        ++block;
    }
    check(block == header.blocks.size() && tones == header.tone_count);
    check(header.sample_count < header.sample_sizes.size() && !header.sample_sizes[0]);
    usize size = 0;
    for (u32 i = 1; i <= header.sample_count; ++i) {
        check(header.sample_sizes[i] % 2 == 0);
        size += header.sample_sizes[i] * kVabSampleSizeScale;
    }
    check(header_size(block) + size == header.bank_bytes);
    return size;
}

void validate(const VabBody& body) {
    for (const auto& frame : body.frames)
        check((frame.filter_shift >> kVabFilterShiftBits) <= kVabMaxAdpcmFilter &&
              (frame.filter_shift & kVabFilterShiftMask) <= kVabMaxAdpcmShift && frame.flags <= kVabMaxAdpcmFlags);
}

template <usize N> std::array<std::byte, N> field(Bytes bytes, usize offset) {
    std::array<std::byte, N> result;
    std::copy_n(bytes.begin() + offset, N, result.begin());
    return result;
}

} // namespace

VabHeader parse_vab_header(Bytes bytes) {
    check(read32(bytes, 0) == kVabMagic && read32(bytes, 4) == kVabVersion);
    auto count = read16(bytes, 18);
    check(count <= kVabProgramCount && bytes.size() == header_size(count));
    std::array<VabProgram, kVabProgramCount> programs;
    usize at = kVabHeaderPrefixBytes;
    for (auto& program : programs) {
        program = {octet(bytes, at),     octet(bytes, at + 1), octet(bytes, at + 2),
                   octet(bytes, at + 3), octet(bytes, at + 4), field<11>(bytes, at + 5)};
        at += kVabProgramBytes;
    }
    std::vector<std::array<VabTone, kVabTonesPerProgram>> blocks(count);
    for (auto& block : blocks) {
        for (auto& tone : block) {
            auto b = bytes.subspan(at, kVabToneBytes);
            tone = {octet(b, 0),   octet(b, 1),   octet(b, 2),   octet(b, 3),    octet(b, 4),
                    octet(b, 5),   octet(b, 6),   octet(b, 7),   field<8>(b, 8), read16(b, 16),
                    read16(b, 18), read16(b, 20), read16(b, 22), field<8>(b, 24)};
            at += kVabToneBytes;
        }
    }
    std::array<u16, kVabSampleTableEntries> sizes;
    for (auto& size : sizes) {
        size = read16(bytes, at);
        at += 2;
    }
    VabHeader header{read32(bytes, 8),
                     read32(bytes, 12),
                     read16(bytes, 16),
                     read16(bytes, 20),
                     read16(bytes, 22),
                     octet(bytes, 24),
                     octet(bytes, 25),
                     field<6>(bytes, 26),
                     programs,
                     std::move(blocks),
                     sizes};
    validate(header);
    return header;
}

Buffer encode_vab_header(const VabHeader& header) {
    validate(header);
    Buffer out;
    out.reserve(header_size(header.blocks.size()));
    for (auto word : {kVabMagic, kVabVersion, header.id, header.bank_bytes}) put32(out, word);
    put16(out, header.reserved);
    put16(out, static_cast<u16>(header.blocks.size()));
    put16(out, header.tone_count);
    put16(out, header.sample_count);
    out.push_back(std::byte{header.volume});
    out.push_back(std::byte{header.pan});
    append(out, header.attributes);
    for (const auto& p : header.programs) {
        for (auto b : {p.tones, p.volume, p.priority, p.mode, p.pan}) out.push_back(std::byte{b});
        append(out, p.attributes);
    }
    for (const auto& block : header.blocks) {
        for (const auto& t : block) {
            for (auto b : {t.priority, t.mode, t.volume, t.pan, t.center, t.shift, t.low, t.high})
                out.push_back(std::byte{b});
            append(out, t.modulation);
            for (auto word : {t.adsr1, t.adsr2, t.program, t.sample}) put16(out, word);
            append(out, t.reserved);
        }
    }
    for (auto size : header.sample_sizes) put16(out, size);
    return out;
}

VabBody parse_vab_body(Bytes bytes) {
    static_assert(sizeof(AdpcmFrame) == kVabAdpcmFrameBytes);
    check(bytes.size() % kVabAdpcmFrameBytes == 0);
    std::vector<AdpcmFrame> frames(bytes.size() / kVabAdpcmFrameBytes);
    if (!bytes.empty()) std::memcpy(frames.data(), bytes.data(), bytes.size());
    VabBody body{std::move(frames)};
    validate(body);
    return body;
}

Buffer encode_vab_body(const VabBody& body) {
    validate(body);
    auto bytes = std::as_bytes(std::span(body.frames));
    return {bytes.begin(), bytes.end()};
}

void validate_bank(const VabHeader& header, const VabBody& body) {
    check(validate(header) == body.frames.size() * sizeof(AdpcmFrame));
    validate(body);
}

} // namespace bof3::retail
