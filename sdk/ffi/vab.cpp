#include <bof3/assets/formats/vab.hpp>

#include "ffi_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

using namespace core;
using openbof::detail::ffi::AsConstBytes;
using openbof::detail::ffi::Guard;

namespace {

struct VabSampleRange {
    u64 offset;
    u32 size;
};

constexpr usize kAdpcmBlockBytes = 16U;
constexpr usize kAdpcmBlockSamples = 28U;
constexpr u32 kVabSampleUnitBytes = 8U;
constexpr u32 kVabFormatVersion = 7U;
constexpr std::array<i32, 5> kAdpcmFilterPos{0, 60, 115, 98, 122};
constexpr std::array<i32, 5> kAdpcmFilterNeg{0, 0, -52, -55, -60};

openbof_status_t ResolveVabSample(const u8* vh_bytes, usize vh_len, usize vb_len, u32 sample_index,
                                  VabSampleRange& out_range) {
    const auto header = bof3::assets::formats::ParseVabHeader(AsConstBytes(vh_bytes, vh_len));
    if (sample_index == 0U || sample_index > header.sample_count) {
        return OPENBOF_STATUS_OUT_OF_RANGE;
    }
    u64 offset = 0U;
    for (u32 i = 1U; i < sample_index; ++i) {
        offset += static_cast<u64>(header.sample_sizes[i]) * kVabSampleUnitBytes;
    }
    const u32 size = static_cast<u32>(header.sample_sizes[sample_index]) * kVabSampleUnitBytes;
    const u64 body_len = static_cast<u64>(vb_len);
    if (offset > body_len || static_cast<u64>(size) > body_len - offset) {
        return OPENBOF_STATUS_INVALID_FORMAT;
    }
    out_range = {offset, size};
    return OPENBOF_STATUS_OK;
}

i16 DecodeAdpcmNibble(u8 nibble, u32 shift, u32 filter, i32& p1, i32& p2) noexcept {
    const auto raw = static_cast<i16>(static_cast<u16>(nibble & 0x0FU) << 12U);
    const i32 scaled = static_cast<i32>(raw >> shift);
    const i32 pred = ((p1 * kAdpcmFilterPos[filter]) >> 6) + ((p2 * kAdpcmFilterNeg[filter]) >> 6);
    const auto out = static_cast<i16>(std::clamp(scaled + pred, -32768, 32767));
    p2 = p1;
    p1 = out;
    return out;
}

void DecodeAdpcmBlock(const u8* block, i16* out_samples, i32& p1, i32& p2) noexcept {
    const u32 raw_shift = static_cast<u32>(block[0] & 0x0FU);
    const u32 shift = raw_shift > 12U ? 9U : raw_shift;
    const u32 raw_filter = static_cast<u32>((block[0] >> 4U) & 0x0FU);
    const u32 filter = raw_filter > 4U ? 0U : raw_filter;
    for (usize i = 0U; i < kAdpcmBlockSamples; ++i) {
        const u8 byte = block[2U + i / 2U];
        const u8 nibble = (i % 2U == 0U) ? (byte & 0x0FU) : static_cast<u8>(byte >> 4U);
        out_samples[i] = DecodeAdpcmNibble(nibble, shift, filter, p1, p2);
    }
}

} // namespace

extern "C" {

openbof_status_t openbof_vab_inspect(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                     openbof_vab_info_t* out_info) {
    if (!vh_bytes || !out_info || (vb_len > 0U && !vb_bytes)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (vh_len > std::numeric_limits<u32>::max() || vb_len > std::numeric_limits<u32>::max()) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto header = bof3::assets::formats::ParseVabHeader(AsConstBytes(vh_bytes, vh_len));
        const auto body_span = vb_bytes != nullptr ? AsConstBytes(vb_bytes, vb_len) : std::span<const std::byte>{};
        const auto body = bof3::assets::formats::ParseVabBody(body_span);
        bof3::assets::formats::ValidateBank(header, body);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->version = kVabFormatVersion;
        out_info->id = header.id;
        out_info->bank_bytes = header.bank_bytes;
        out_info->header_bytes = static_cast<u32>(vh_len);
        out_info->body_bytes = static_cast<u32>(vb_len);
        out_info->program_blocks = static_cast<u32>(header.blocks.size());
        out_info->tone_count = header.tone_count;
        out_info->sample_count = header.sample_count;
        out_info->adpcm_frames = static_cast<u32>(body.frames.size());
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_vab_sample_info(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                         u32 sample_index, u64* out_offset, u32* out_bytes) {
    if (!vh_bytes || !out_offset || !out_bytes || (vb_len > 0U && !vb_bytes)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        VabSampleRange range{};
        const auto status = ResolveVabSample(vh_bytes, vh_len, vb_len, sample_index, range);
        if (status != OPENBOF_STATUS_OK) {
            return status;
        }
        *out_offset = range.offset;
        *out_bytes = range.size;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_vab_decode_sample_pcm16(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                                 u32 sample_index, i16* out_pcm, usize pcm_cap_samples,
                                                 usize* out_samples) {
    if (!vh_bytes || !out_samples || (vb_len > 0U && !vb_bytes) || (out_pcm == nullptr && pcm_cap_samples != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        VabSampleRange range{};
        const auto status = ResolveVabSample(vh_bytes, vh_len, vb_len, sample_index, range);
        if (status != OPENBOF_STATUS_OK) {
            return status;
        }
        const usize blocks = static_cast<usize>(range.size) / kAdpcmBlockBytes;
        const usize required = blocks * kAdpcmBlockSamples;
        *out_samples = required;
        if (out_pcm == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (pcm_cap_samples < required) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        i32 p1 = 0;
        i32 p2 = 0;
        for (usize b = 0U; b < blocks; ++b) {
            const u8* block = vb_bytes + static_cast<usize>(range.offset) + b * kAdpcmBlockBytes;
            DecodeAdpcmBlock(block, out_pcm + b * kAdpcmBlockSamples, p1, p2);
        }
        return OPENBOF_STATUS_OK;
    });
}

} // extern "C"
