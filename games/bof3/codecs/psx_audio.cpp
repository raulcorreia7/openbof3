#include <bof3/assets/codecs/adpcm.hpp>
#include <bof3/assets/codecs/str.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <bof3/assets/formats/sep.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <bof3/psx/audio.h>

#include "psx_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace {

constexpr core::usize kVabSampleUnitBytes = 8u;
constexpr core::u32 kVabFormatVersion = 7u;
constexpr core::usize kRawMode2SubhdrOff = 16u;
constexpr core::usize kRawMode2DataOff = 24u;
constexpr core::usize kIsoStrHeaderOff = 0u;
constexpr core::usize kStrChunkOff = 4u;
constexpr core::usize kStrChunkCountOff = 6u;
constexpr core::usize kStrFrameOff = 8u;
constexpr core::usize kStrHeaderBytes = 32u;
constexpr core::u32 kStrMagic = 0x80010160u;
constexpr core::usize kFilterCount = 5u;
constexpr core::u32 kMaxShift = 12u;
constexpr core::i32 kPredShift = 6;
constexpr core::i32 kSampleShift = 12;
constexpr core::i32 kHalfStep = static_cast<core::i32>(1u << 11u);
constexpr core::u8 kNibbleMask = 0x0Fu;
constexpr core::u32 kNibbleShift = 4u;
constexpr core::i32 kMinS4 = -8;
constexpr core::i32 kMaxS4 = 7;
constexpr core::i32 kI16Min = -32768;
constexpr core::i32 kI16Max = 32767;
constexpr core::u8 kByteMask = 0xFFu;
constexpr core::u32 kByteShift1 = 8u;
constexpr core::u32 kByteShift2 = 16u;
constexpr core::u32 kByteShift3 = 24u;
constexpr core::u8 kMidiTempoMeta = 0x51u;
constexpr core::u8 kMidiTempoLen = 0x03u;
constexpr core::u8 kMidiMetaPrefix = 0xFFu;
constexpr core::usize kByteIndex3 = 3u;
constexpr core::u32 kXaBitsPerSample8 = 8u;
constexpr core::u32 kXaBitsPerSample4 = 4u;
constexpr core::usize kMidiHeaderReserve = 22u;
constexpr core::u32 kMidiHeaderLength = 6u;

constexpr std::array<core::i32, kFilterCount> kPosCoeff = {0, 60, 115, 98, 122};
constexpr std::array<core::i32, kFilterCount> kNegCoeff = {0, 0, -52, -55, -60};

[[nodiscard]] core::u16 ReadU16Le(const core::u8* p) noexcept {
    return static_cast<core::u16>(p[0]) | static_cast<core::u16>(static_cast<core::u16>(p[1]) << kByteShift1);
}

[[nodiscard]] core::u32 ReadU32Le(const core::u8* p) noexcept {
    return static_cast<core::u32>(p[0]) | (static_cast<core::u32>(p[1]) << kByteShift1) |
           (static_cast<core::u32>(p[2]) << kByteShift2) | (static_cast<core::u32>(p[kByteIndex3]) << kByteShift3);
}

void PutBe16(std::vector<core::u8>& out, core::u16 v) {
    out.push_back(static_cast<core::u8>((static_cast<core::u32>(v) >> kByteShift1) & kByteMask));
    out.push_back(static_cast<core::u8>(static_cast<core::u32>(v) & kByteMask));
}

void PutBe32(std::vector<core::u8>& out, core::u32 v) {
    for (auto shift = static_cast<core::i32>(kByteShift3); shift >= 0; shift -= static_cast<core::i32>(kByteShift1)) {
        out.push_back(static_cast<core::u8>((v >> static_cast<core::u32>(shift)) & kByteMask));
    }
}

[[nodiscard]] core::ByteSpan SliceMode2FromSector(bof3_bytes_view_t sector) noexcept {
    const core::ByteSpan raw = psx_codecs::ToByteSpan(sector);
    if (raw.size() == bof3::assets::codecs::str::kRawSectorBytes) {
        return raw.subspan(kRawMode2SubhdrOff, bof3::assets::codecs::xa::kSectorBytes);
    }
    if (raw.size() == bof3::assets::codecs::xa::kSectorBytes) return raw;
    return {};
}

[[nodiscard]] core::i32 FloorDivPow2(core::i32 value, core::u32 shift) noexcept {
    const auto div = static_cast<core::i32>(1u << shift);
    if (value >= 0) return value / div;
    return -((-value + div - 1) / div);
}

[[nodiscard]] core::u64 EvaluateAdpcmCandidate(const core::i16* pcm, core::usize filter, core::u32 shift,
                                               core::i32 init_p1, core::i32 init_p2,
                                               std::array<core::u8, BOF3_ADPCM_BLOCK_SAMPLES>& nibs, core::i32& end_p1,
                                               core::i32& end_p2) noexcept {
    const core::i32 f0 = kPosCoeff[filter];
    const core::i32 f1 = kNegCoeff[filter];
    constexpr auto kPredShiftU = static_cast<core::u32>(kPredShift);
    constexpr auto kSampleShiftU = static_cast<core::u32>(kSampleShift);
    core::i32 p1 = init_p1;
    core::i32 p2 = init_p2;
    core::u64 err = 0u;
    for (core::usize i = 0u; i < BOF3_ADPCM_BLOCK_SAMPLES; ++i) {
        const core::i32 pred = FloorDivPow2(p1 * f0 + p2 * f1, kPredShiftU);
        const core::i32 residual = static_cast<core::i32>(pcm[i]) - pred;
        const core::i32 q_in =
            shift == 0u ? FloorDivPow2(residual, kSampleShiftU)
                        : FloorDivPow2(static_cast<core::i32>(static_cast<core::u32>(residual) << shift) + kHalfStep,
                                       kSampleShiftU);
        const core::i32 q = std::clamp(q_in, kMinS4, kMaxS4);
        nibs[i] = static_cast<core::u8>(static_cast<core::u32>(q) & kNibbleMask);
        const auto s4 =
            static_cast<core::i32>(static_cast<core::i16>(static_cast<core::u32>(nibs[i]) << kSampleShiftU));
        const core::i32 recon = std::clamp(FloorDivPow2(s4, shift) + pred, kI16Min, kI16Max);
        const core::i64 diff = static_cast<core::i64>(pcm[i]) - recon;
        err += static_cast<core::u64>(diff * diff);
        p2 = p1;
        p1 = recon;
    }
    end_p1 = p1;
    end_p2 = p2;
    return err;
}

[[nodiscard]] bof3_status_t ResolveVabSampleRange(bof3_vab_bank_view_t bank, core::u32 sample_index, core::u64& offset,
                                                  core::u32& size_bytes) {
    const auto header = bof3::assets::formats::ParseVabHeader(psx_codecs::ToByteSpan(bank.vh_bytes));
    if (sample_index == 0u || sample_index > header.sample_count) return BOF3_STATUS_NOT_FOUND;
    offset = 0u;
    for (core::u32 i = 1u; i < sample_index; ++i) {
        offset += static_cast<core::u64>(header.sample_sizes[i]) * kVabSampleUnitBytes;
    }
    size_bytes =
        static_cast<core::u32>(header.sample_sizes[sample_index]) * static_cast<core::u32>(kVabSampleUnitBytes);
    if (offset > bank.vb_bytes.size || size_bytes > bank.vb_bytes.size - offset) return BOF3_STATUS_CORRUPT_DATA;
    return BOF3_STATUS_OK;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_adpcm_decode_block(bof3_adpcm_state_t* state,
                                                    const core::u8 block[BOF3_ADPCM_BLOCK_BYTES],
                                                    core::i16 out_pcm[BOF3_ADPCM_BLOCK_SAMPLES], core::u8* out_flags) {
    if (state == nullptr || block == nullptr || out_pcm == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    bof3::assets::codecs::adpcm::PredictorState pred{state->hist[0], state->hist[1]};
    const core::ByteSpan in{reinterpret_cast<const core::byte*>(block), BOF3_ADPCM_BLOCK_BYTES};
    std::span<core::i16, BOF3_ADPCM_BLOCK_SAMPLES> out{out_pcm, BOF3_ADPCM_BLOCK_SAMPLES};
    bof3::assets::codecs::adpcm::DecodeBlock(in, pred, out);
    state->hist[0] = pred.prev1;
    state->hist[1] = pred.prev2;
    if (out_flags != nullptr) *out_flags = block[1];
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_adpcm_encode_block(bof3_adpcm_state_t* state,
                                                    const core::i16 pcm[BOF3_ADPCM_BLOCK_SAMPLES], core::u8 loop_flags,
                                                    core::u8 out_block[BOF3_ADPCM_BLOCK_BYTES]) {
    if (state == nullptr || pcm == nullptr || out_block == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    core::u64 best_err = std::numeric_limits<core::u64>::max();
    core::usize best_filter = 0u;
    core::u32 best_shift = 0u;
    core::i32 best_p1 = state->hist[0];
    core::i32 best_p2 = state->hist[1];
    std::array<core::u8, BOF3_ADPCM_BLOCK_SAMPLES> best_nibs{};
    std::array<core::u8, BOF3_ADPCM_BLOCK_SAMPLES> cand_nibs{};
    for (core::usize f = 0u; f < kFilterCount; ++f) {
        for (core::u32 s = 0u; s <= kMaxShift; ++s) {
            core::i32 p1 = 0;
            core::i32 p2 = 0;
            const core::u64 err = EvaluateAdpcmCandidate(pcm, f, s, state->hist[0], state->hist[1], cand_nibs, p1, p2);
            if (err < best_err) {
                best_err = err;
                best_filter = f;
                best_shift = s;
                best_p1 = p1;
                best_p2 = p2;
                best_nibs = cand_nibs;
            }
        }
    }
    out_block[0] = static_cast<core::u8>((best_filter << kNibbleShift) | (best_shift & kNibbleMask));
    out_block[1] = loop_flags;
    for (core::usize i = 0u; i < BOF3_ADPCM_BLOCK_SAMPLES; i += 2u) {
        const core::u32 lo = best_nibs[i];
        const core::u32 hi = best_nibs[i + 1u];
        out_block[2u + i / 2u] = static_cast<core::u8>(lo | (hi << kNibbleShift));
    }
    state->hist[0] = static_cast<core::i16>(best_p1);
    state->hist[1] = static_cast<core::i16>(best_p2);
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_xa_parse_header(bof3_bytes_view_t sector_2336_or_2352, bof3_xa_header_t* out_header) {
    if (out_header == nullptr || !psx_codecs::ValidView(sector_2336_or_2352) ||
        !psx_codecs::HeaderOk(&out_header->header, sizeof(*out_header))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan mode2 = SliceMode2FromSector(sector_2336_or_2352);
    if (mode2.empty()) return BOF3_STATUS_CORRUPT_DATA;
    const auto parsed = bof3::assets::codecs::xa::ParseHeader(mode2);
    if (!parsed) return BOF3_STATUS_CORRUPT_DATA;
    std::memset(out_header, 0, sizeof(*out_header));
    out_header->header = psx_codecs::MakeHeader(sizeof(*out_header));
    out_header->sample_rate_hz = parsed->SampleRateHz();
    out_header->channels = parsed->IsStereo() ? 2u : 1u;
    out_header->bits_per_sample = parsed->Is8Bit() ? kXaBitsPerSample8 : kXaBitsPerSample4;
    out_header->flags =
        (parsed->IsStereo() ? BOF3_XA_FLAG_STEREO : 0u) | (parsed->Is8Bit() ? BOF3_XA_FLAG_8BIT : 0u) |
        ((parsed->coding & bof3::assets::codecs::xa::kCodingHalfRateFlag) ? BOF3_XA_FLAG_HALF_RATE : 0u);
    out_header->file_number = parsed->file;
    out_header->channel_id = parsed->channel;
    out_header->submode = parsed->submode;
    out_header->coding_info = parsed->coding;
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_xa_decode_sector(bof3_xa_state_t* state, bof3_bytes_view_t sector_2336_or_2352,
                                                  core::i16* out_pcm, core::usize out_sample_capacity,
                                                  core::usize* out_frames_written) {
    if (state == nullptr || out_frames_written == nullptr || !psx_codecs::ValidView(sector_2336_or_2352) ||
        (out_pcm == nullptr && out_sample_capacity != 0u)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan mode2 = SliceMode2FromSector(sector_2336_or_2352);
    if (mode2.empty()) return BOF3_STATUS_CORRUPT_DATA;
    const auto hdr = bof3::assets::codecs::xa::ParseHeader(mode2);
    if (!hdr) return BOF3_STATUS_CORRUPT_DATA;
    const core::usize channels = hdr->IsStereo() ? 2u : 1u;
    const core::usize required_samples =
        hdr->Is8Bit() ? bof3::assets::codecs::xa::kMaxSectorSamples8Bit : bof3::assets::codecs::xa::kMaxSectorSamples;
    *out_frames_written = required_samples / channels;
    if (out_pcm == nullptr || out_sample_capacity < required_samples) return BOF3_STATUS_BUFFER_TOO_SMALL;

    bof3::assets::codecs::xa::PredictorState xa_state{};
    xa_state.prev1 = {state->channels[0].hist[0], state->channels[1].hist[0]};
    xa_state.prev2 = {state->channels[0].hist[1], state->channels[1].hist[1]};
    const auto res =
        bof3::assets::codecs::xa::DecodeSector(mode2, xa_state, std::span<core::i16>{out_pcm, out_sample_capacity});
    if (!res) return BOF3_STATUS_CORRUPT_DATA;
    state->channels[0].hist[0] = static_cast<core::i16>(xa_state.prev1[0]);
    state->channels[0].hist[1] = static_cast<core::i16>(xa_state.prev2[0]);
    state->channels[1].hist[0] = static_cast<core::i16>(xa_state.prev1[1]);
    state->channels[1].hist[1] = static_cast<core::i16>(xa_state.prev2[1]);
    *out_frames_written = *res / channels;
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_vab_inspect(bof3_vab_bank_view_t bank, bof3_vab_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(bank.vh_bytes) || !psx_codecs::ValidView(bank.vb_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto header = bof3::assets::formats::ParseVabHeader(psx_codecs::ToByteSpan(bank.vh_bytes));
        const auto vb = psx_codecs::ToByteSpan(bank.vb_bytes);
        if (!vb.empty()) bof3::assets::formats::ValidateBank(header, vb);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->version = kVabFormatVersion;
        out_info->program_count = static_cast<core::u32>(header.blocks.size());
        out_info->tone_count = header.tone_count;
        out_info->sample_count = header.sample_count;
        out_info->body_bytes = static_cast<core::u32>(vb.size());
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_vab_get_sample_info(bof3_vab_bank_view_t bank, core::u32 sample_index,
                                                     bof3_vab_sample_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(bank.vh_bytes) || !psx_codecs::ValidView(bank.vb_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        core::u64 offset = 0u;
        core::u32 size_bytes = 0u;
        if (const bof3_status_t st = ResolveVabSampleRange(bank, sample_index, offset, size_bytes);
            st != BOF3_STATUS_OK) {
            return st;
        }
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->index = sample_index;
        out_info->offset_bytes = static_cast<core::u32>(offset);
        out_info->size_bytes = size_bytes;
        out_info->sample_count = (size_bytes / BOF3_ADPCM_BLOCK_BYTES) * BOF3_ADPCM_BLOCK_SAMPLES;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_vab_decode_sample_pcm16(bof3_vab_bank_view_t bank, core::u32 sample_index,
                                                         bof3_pcm16_mut_view_t out_pcm,
                                                         core::usize* out_required_samples) {
    if (out_required_samples == nullptr || !psx_codecs::ValidView(bank.vh_bytes) ||
        !psx_codecs::ValidView(bank.vb_bytes) || (out_pcm.data == nullptr && out_pcm.sample_count != 0u)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        core::u64 offset = 0u;
        core::u32 size_bytes = 0u;
        if (const bof3_status_t st = ResolveVabSampleRange(bank, sample_index, offset, size_bytes);
            st != BOF3_STATUS_OK) {
            return st;
        }
        const core::usize blocks = size_bytes / BOF3_ADPCM_BLOCK_BYTES;
        const core::usize required = blocks * BOF3_ADPCM_BLOCK_SAMPLES;
        *out_required_samples = required;
        if (out_pcm.data == nullptr || out_pcm.sample_count < required) return BOF3_STATUS_BUFFER_TOO_SMALL;
        bof3::assets::codecs::adpcm::PredictorState pred{};
        const core::ByteSpan vb = psx_codecs::ToByteSpan(bank.vb_bytes);
        for (core::usize b = 0u; b < blocks; ++b) {
            const core::ByteSpan blk =
                vb.subspan(static_cast<core::usize>(offset) + b * BOF3_ADPCM_BLOCK_BYTES, BOF3_ADPCM_BLOCK_BYTES);
            std::span<core::i16, BOF3_ADPCM_BLOCK_SAMPLES> dst{out_pcm.data + b * BOF3_ADPCM_BLOCK_SAMPLES,
                                                               BOF3_ADPCM_BLOCK_SAMPLES};
            bof3::assets::codecs::adpcm::DecodeBlock(blk, pred, dst);
        }
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_sep_inspect(bof3_bytes_view_t sep_bytes, bof3_sep_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(sep_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto pkg = bof3::assets::formats::ParseSep(psx_codecs::ToByteSpan(sep_bytes));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->sequence_count = static_cast<core::u32>(pkg.sequences.size());
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_sep_get_sequence_info(bof3_bytes_view_t sep_bytes, core::u32 index,
                                                       bof3_sep_sequence_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(sep_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto pkg = bof3::assets::formats::ParseSep(psx_codecs::ToByteSpan(sep_bytes));
        if (index >= pkg.sequences.size()) return BOF3_STATUS_NOT_FOUND;
        constexpr core::usize kSepHdrBytes = 6u;
        constexpr core::usize kSeqHdrBytes = 13u;
        core::usize offset = kSepHdrBytes;
        for (core::u32 i = 0u; i < index; ++i) offset += kSeqHdrBytes + pkg.sequences[i].score.size();
        const auto& seq = pkg.sequences[index];
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->index = index;
        out_info->offset_bytes = static_cast<core::u32>(offset);
        out_info->size_bytes = static_cast<core::u32>(seq.score.size());
        out_info->ticks_per_quarter = seq.ticks_per_quarter;
        out_info->initial_tempo_us = seq.microseconds_per_quarter;
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_sep_to_midi(bof3_bytes_view_t sep_bytes, core::u32 index,
                                             bof3_mut_bytes_view_t out_midi, core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(sep_bytes) || !psx_codecs::ValidMutView(out_midi)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto pkg = bof3::assets::formats::ParseSep(psx_codecs::ToByteSpan(sep_bytes));
        if (index >= pkg.sequences.size()) return BOF3_STATUS_NOT_FOUND;
        const auto& seq = pkg.sequences[index];
        std::vector<core::u8> midi;
        constexpr core::u32 kTempoBytes = 7u;
        midi.reserve(kMidiHeaderReserve + kTempoBytes + seq.score.size());
        midi.insert(midi.end(), {'M', 'T', 'h', 'd'});
        PutBe32(midi, kMidiHeaderLength);
        PutBe16(midi, 0u);
        PutBe16(midi, 1u);
        PutBe16(midi, seq.ticks_per_quarter);
        midi.insert(midi.end(), {'M', 'T', 'r', 'k'});
        PutBe32(midi, kTempoBytes + static_cast<core::u32>(seq.score.size()));
        midi.push_back(0u);
        midi.push_back(kMidiMetaPrefix);
        midi.push_back(kMidiTempoMeta);
        midi.push_back(kMidiTempoLen);
        midi.push_back(static_cast<core::u8>((seq.microseconds_per_quarter >> kByteShift2) & kByteMask));
        midi.push_back(static_cast<core::u8>((seq.microseconds_per_quarter >> kByteShift1) & kByteMask));
        midi.push_back(static_cast<core::u8>(seq.microseconds_per_quarter & kByteMask));
        for (const core::byte b : seq.score) midi.push_back(std::to_integer<core::u8>(b));
        return psx_codecs::CopySized(core::ByteSpan{reinterpret_cast<const core::byte*>(midi.data()), midi.size()},
                                     out_midi, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_str_inspect_sector(bof3_bytes_view_t sector, bof3_str_sector_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(sector) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const core::ByteSpan raw = psx_codecs::ToByteSpan(sector);
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
    core::usize payload_off = kIsoStrHeaderOff;
    if (raw.size() == bof3::assets::codecs::str::kRawSectorBytes) {
        payload_off = kRawMode2DataOff;
    } else if (raw.size() == bof3::assets::codecs::xa::kSectorBytes) {
        payload_off = bof3::assets::codecs::xa::kSubheaderBytes;
    } else if (raw.size() != bof3::assets::codecs::str::kIsoSectorBytes) {
        return BOF3_STATUS_CORRUPT_DATA;
    }
    if (payload_off != 0u) {
        const core::ByteSpan mode2 = SliceMode2FromSector(sector);
        if (const auto hdr = bof3::assets::codecs::xa::ParseHeader(mode2); hdr && hdr->IsAudio()) {
            out_info->kind_flags = BOF3_STR_SECTOR_AUDIO;
            out_info->payload_offset = static_cast<core::u32>(payload_off);
            out_info->payload_size = static_cast<core::u32>(raw.size() - payload_off);
            return BOF3_STATUS_OK;
        }
    }
    if (raw.size() < payload_off + kStrHeaderBytes) return BOF3_STATUS_CORRUPT_DATA;
    const core::u8* p = sector.data + payload_off;
    if (ReadU32Le(p) != kStrMagic) return BOF3_STATUS_CORRUPT_DATA;
    out_info->kind_flags = BOF3_STR_SECTOR_VIDEO;
    out_info->chunk_number = ReadU16Le(p + kStrChunkOff);
    out_info->chunk_count = ReadU16Le(p + kStrChunkCountOff);
    out_info->frame_number = ReadU32Le(p + kStrFrameOff);
    out_info->payload_offset = static_cast<core::u32>(payload_off + kStrHeaderBytes);
    out_info->payload_size = static_cast<core::u32>(bof3::assets::codecs::str::kChunkPayloadBytes);
    return BOF3_STATUS_OK;
}

} // extern "C"
