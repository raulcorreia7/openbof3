#include <bof3/assets/formats/vab.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace bof3::assets::formats {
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
constexpr usize kVabVersionOffset = 4u;
constexpr usize kVabIdOffset = 8u;
constexpr usize kVabBankBytesOffset = 12u;
constexpr usize kVabReservedOffset = 16u;
constexpr usize kVabProgramCountOffset = 18u;
constexpr usize kVabToneCountOffset = 20u;
constexpr usize kVabSampleCountOffset = 22u;
constexpr usize kVabVolumeOffset = 24u;
constexpr usize kVabPanOffset = 25u;
constexpr usize kVabAttrsOffset = 26u;
constexpr usize kVabHeaderAttrBytes = 6u;
constexpr usize kProgramModeOffset = 3u;
constexpr usize kProgramPanOffset = 4u;
constexpr usize kProgramAttrsOffset = 5u;
constexpr usize kTonePanOffset = 3u;
constexpr usize kToneCenterOffset = 4u;
constexpr usize kToneShiftOffset = 5u;
constexpr usize kToneLowOffset = 6u;
constexpr usize kToneHighOffset = 7u;
constexpr usize kToneModulationOffset = 8u;
constexpr usize kToneAdsr1Offset = 16u;
constexpr usize kToneAdsr2Offset = 18u;
constexpr usize kToneProgramOffset = 20u;
constexpr usize kToneSampleOffset = 22u;
constexpr usize kToneReservedOffset = 24u;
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

void CheckAdpcmFrameHeader(u8 filter_shift, u8 flags) {
    Check((filter_shift >> kVabFilterShiftBits) <= kVabMaxAdpcmFilter &&
          (filter_shift & kVabFilterShiftMask) <= kVabMaxAdpcmShift && flags <= kVabMaxAdpcmFlags);
}

void Validate(const VabBody& body) {
    for (const auto& frame : body.frames) CheckAdpcmFrameHeader(frame.filter_shift, frame.flags);
}

void ValidateBodyBytesImpl(Bytes bytes) {
    Check(bytes.size() % kVabAdpcmFrameBytes == 0);
    for (usize offset = 0; offset < bytes.size(); offset += kVabAdpcmFrameBytes) {
        CheckAdpcmFrameHeader(Octet(bytes, offset), Octet(bytes, offset + 1u));
    }
}

template <usize N> std::array<std::byte, N> Field(Bytes bytes, usize offset) {
    std::array<std::byte, N> result;
    std::copy_n(bytes.begin() + offset, N, result.begin());
    return result;
}

} // namespace

VabHeader ParseVabHeader(Bytes bytes) {
    Check(Read32(bytes, 0) == kVabMagic && Read32(bytes, kVabVersionOffset) == kVabVersion);
    auto count = Read16(bytes, kVabProgramCountOffset);
    Check(count <= kVabProgramCount && bytes.size() == HeaderSize(count));
    std::array<VabProgram, kVabProgramCount> programs;
    usize at = kVabHeaderPrefixBytes;
    for (auto& program : programs) {
        program = {Octet(bytes, at),
                   Octet(bytes, at + 1),
                   Octet(bytes, at + 2),
                   Octet(bytes, at + kProgramModeOffset),
                   Octet(bytes, at + kProgramPanOffset),
                   Field<kVabProgramAttributeBytes>(bytes, at + kProgramAttrsOffset)};
        at += kVabProgramBytes;
    }
    std::vector<std::array<VabTone, kVabTonesPerProgram>> blocks(count);
    for (auto& block : blocks) {
        for (auto& tone : block) {
            auto b = bytes.subspan(at, kVabToneBytes);
            tone = {Octet(b, 0),
                    Octet(b, 1),
                    Octet(b, 2),
                    Octet(b, kTonePanOffset),
                    Octet(b, kToneCenterOffset),
                    Octet(b, kToneShiftOffset),
                    Octet(b, kToneLowOffset),
                    Octet(b, kToneHighOffset),
                    Field<kVabToneModulationBytes>(b, kToneModulationOffset),
                    Read16(b, kToneAdsr1Offset),
                    Read16(b, kToneAdsr2Offset),
                    Read16(b, kToneProgramOffset),
                    Read16(b, kToneSampleOffset),
                    Field<kVabToneReservedBytes>(b, kToneReservedOffset)};
            at += kVabToneBytes;
        }
    }
    std::array<u16, kVabSampleTableEntries> sizes;
    for (auto& size : sizes) {
        size = Read16(bytes, at);
        at += 2;
    }
    VabHeader header{Read32(bytes, kVabIdOffset),
                     Read32(bytes, kVabBankBytesOffset),
                     Read16(bytes, kVabReservedOffset),
                     Read16(bytes, kVabToneCountOffset),
                     Read16(bytes, kVabSampleCountOffset),
                     Octet(bytes, kVabVolumeOffset),
                     Octet(bytes, kVabPanOffset),
                     Field<kVabHeaderAttrBytes>(bytes, kVabAttrsOffset),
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
    ValidateBodyBytesImpl(bytes);
    std::vector<AdpcmFrame> frames(bytes.size() / kVabAdpcmFrameBytes);
    if (!bytes.empty()) std::memcpy(frames.data(), bytes.data(), bytes.size());
    return VabBody{std::move(frames)};
}

Buffer EncodeVabBody(const VabBody& body) {
    Validate(body);
    auto bytes = std::as_bytes(std::span(body.frames));
    return {bytes.begin(), bytes.end()};
}

void ValidateVabBodyBytes(Bytes bytes) {
    ValidateBodyBytesImpl(bytes);
}

void ValidateBank(const VabHeader& header, const VabBody& body) {
    Check(Validate(header) == body.frames.size() * sizeof(AdpcmFrame));
    Validate(body);
}

void ValidateBank(const VabHeader& header, Bytes body_bytes) {
    Check(Validate(header) == body_bytes.size());
    ValidateBodyBytesImpl(body_bytes);
}

} // namespace bof3::assets::formats
