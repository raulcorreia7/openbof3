#include <bof3/assets/codecs/adpcm.hpp>
#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/assets/codecs/mdec_internal.hpp>
#include <bof3/assets/codecs/str.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <span>
#include <vector>

namespace {

using namespace core;
using fixtures::PutLe16;
using fixtures::PutLe32;
namespace adpcm = bof3::assets::codecs::adpcm;
namespace mdec = bof3::assets::codecs::mdec;
namespace str = bof3::assets::codecs::str;
namespace xa = bof3::assets::codecs::xa;

std::vector<byte> MakeValidMdecV2Bitstream(u16 width, u16 height, u16 qscale, u32 y_dc10) {
    const usize total_blocks = ((usize{width} + 15u) / 16u) * ((usize{height} + 15u) / 16u) * 6u;
    std::vector<u16> words;
    u32 bit_buf = 0u;
    u32 bit_count = 0u;
    const auto push_bits = [&](u32 val, u32 cnt) {
        bit_buf = (bit_buf << cnt) | (val & ((1u << cnt) - 1u));
        bit_count += cnt;
        while (bit_count >= 16u) {
            bit_count -= 16u;
            words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
        }
    };
    for (usize b = 0u; b < total_blocks; ++b) {
        push_bits((b % 6u) >= 2u ? (y_dc10 & 0x3FFu) : 0u, 10u);
        push_bits(0x02u, 2u);
    }
    if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));

    std::vector<byte> out(mdec::kHeaderBytes + words.size() * 2u, byte{0});
    PutLe16(out, 0u, static_cast<u16>(words.size()));
    PutLe16(out, 2u, str::kFrameMagic);
    PutLe16(out, 4u, qscale);
    PutLe16(out, 6u, 2u);
    for (usize i = 0u; i < words.size(); ++i) PutLe16(out, mdec::kHeaderBytes + i * 2u, words[i]);
    return out;
}

std::vector<byte> MakeXaAudioSector(u8 channel, u8 coding) {
    std::vector<byte> sec(xa::kSectorBytes, byte{0});
    sec[0] = byte{1};
    sec[1] = static_cast<byte>(channel);
    sec[2] = static_cast<byte>(xa::kSubmodeAudioFlag | xa::kSubmodeForm2Flag);
    sec[3] = static_cast<byte>(coding);
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    sec[12u] = sec[13u] = byte{0x02};
    for (usize s = 0u; s < xa::kSamplesPerBlock; ++s) sec[24u + s * 4u] = byte{0x75};
    return sec;
}

std::vector<byte> MakeXa8BitAudioSector(u8 channel, u8 coding, u8 hdr_byte, u8 payload_seed) {
    std::vector<byte> sec(xa::kSectorBytes, byte{0});
    sec[0] = byte{1};
    sec[1] = static_cast<byte>(channel);
    sec[2] = static_cast<byte>(xa::kSubmodeAudioFlag | xa::kSubmodeForm2Flag);
    sec[3] = static_cast<byte>(coding | xa::kCoding8BitFlag);
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    for (usize g = 0u; g < xa::kSoundGroupsPerSector; ++g) {
        const usize base = xa::kSubheaderBytes + g * xa::kSoundGroupBytes;
        for (usize u = 0u; u < xa::kBlocksPerGroup8Bit; ++u) {
            sec[base + 4u + u] = static_cast<byte>(hdr_byte);
        }
        for (usize s = 0u; s < xa::kSamplesPerBlock; ++s) {
            for (usize u = 0u; u < xa::kBlocksPerGroup8Bit; ++u) {
                const u8 val = static_cast<u8>(payload_seed + g * 3u + s * 5u + u * 31u);
                sec[base + 16u + s * 4u + u] = static_cast<byte>(val);
            }
        }
    }
    return sec;
}

std::vector<byte> MakeStrVideoSector2336(u32 frame_num, u16 width, u16 height, ByteSpan bs) {
    std::vector<byte> sec(str::kSectorBytes, byte{0});
    sec[0] = sec[1] = byte{1};
    sec[2] = static_cast<byte>(xa::kSubmodeVideoFlag);
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    constexpr usize kOff = xa::kSubheaderBytes;
    PutLe32(sec, kOff + 0u, str::kSectorMagic);
    PutLe16(sec, kOff + 6u, 1u);
    PutLe32(sec, kOff + 8u, frame_num);
    PutLe32(sec, kOff + 12u, static_cast<u32>(bs.size()));
    PutLe16(sec, kOff + 16u, width);
    PutLe16(sec, kOff + 18u, height);
    PutLe16(sec, kOff + 20u, 1u);
    PutLe16(sec, kOff + 22u, str::kFrameMagic);
    PutLe16(sec, kOff + 26u, 2u);
    std::memcpy(sec.data() + kOff + str::kVideoHeaderBytes, bs.data(), bs.size());
    return sec;
}

} // namespace

TEST_CASE("bof3::assets::codecs::adpcm clamping and full filter/shift reference parity") {
    std::array<byte, adpcm::kBlockBytes> inv{};
    inv[0] = byte{0x7F};
    for (usize i = 0u; i < 14u; ++i) inv[2u + i] = (i & 1u) == 0u ? byte{0x77} : byte{0x99};
    auto clamped = inv;
    clamped[0] = byte{0x09};
    adpcm::PredictorState sa{1234, -567};
    adpcm::PredictorState sb{1234, -567};
    std::array<i16, adpcm::kBlockSamples> oa{};
    std::array<i16, adpcm::kBlockSamples> ob{};
    adpcm::DecodeBlock(inv, sa, oa);
    adpcm::DecodeBlock(clamped, sb, ob);
    CHECK((sa.prev1 == sb.prev1 && sa.prev2 == sb.prev2 && oa == ob));
    CHECK(std::ranges::any_of(oa, [](i16 v) { return v != 0; }));

    constexpr std::array<i32, 5> kPos = {0, 60, 115, 98, 122};
    constexpr std::array<i32, 5> kNeg = {0, 0, -52, -55, -60};
    std::array<byte, adpcm::kBlockBytes> blk{};
    for (usize i = 0u; i < 14u; ++i) blk[2u + i] = static_cast<byte>(((i * 5u + 3u) << 4u) | ((i * 7u + 1u) & 0x0Fu));
    for (u8 f = 0u; f <= 4u; ++f) {
        for (u8 sh = 0u; sh <= 12u; ++sh) {
            blk[0] = static_cast<byte>((f << 4u) | sh);
            adpcm::PredictorState st{12000, -14000};
            std::array<i16, adpcm::kBlockSamples> got{};
            std::array<i16, adpcm::kBlockSamples> ref{};
            adpcm::DecodeBlock(blk, st, got);
            i32 p1 = 12000;
            i32 p2 = -14000;
            auto step = [&](u16 nib) {
                const i32 s = std::clamp((static_cast<i32>(static_cast<i16>(nib << 12u)) >> sh) +
                                             ((p1 * kPos[f]) >> 6) + ((p2 * kNeg[f]) >> 6),
                                         -32768, 32767);
                p2 = p1;
                p1 = s;
                return static_cast<i16>(s);
            };
            for (usize i = 0u; i < 14u; ++i) {
                const u8 pk = std::to_integer<u8>(blk[2u + i]);
                ref[i * 2u] = step(static_cast<u16>(pk & 0x0Fu));
                ref[i * 2u + 1u] = step(static_cast<u16>(pk >> 4u));
            }
            CHECK((got == ref && st.prev1 == static_cast<i16>(p1) && st.prev2 == static_cast<i16>(p2)));
        }
    }
}

TEST_CASE("bof3::assets::codecs::xa and mdec decode + SIMD bit-exact parity") {
    const auto stereo = MakeXaAudioSector(2u, xa::kCodingStereoFlag);
    const auto hdr = xa::ParseHeader(stereo);
    REQUIRE(hdr.has_value());
    CHECK((hdr->channel == 2u && hdr->IsAudio() && hdr->IsStereo() && hdr->SampleRateHz() == xa::kFullSampleRateHz));
    xa::PredictorState xst{};
    std::array<i16, xa::kMaxSectorSamples> pcm{};
    CHECK(xa::DecodeSector(stereo, xst, pcm).value_or(0u) == xa::kMaxSectorSamples);
    CHECK(std::ranges::any_of(pcm, [](i16 v) { return v != 0; }));
    auto bad = stereo;
    bad[5] = byte{0xFF};
    CHECK_FALSE(xa::ParseHeader(bad).has_value());
    CHECK_FALSE(xa::DecodeSector(bad, xst, pcm).has_value());

    const auto bs = MakeValidMdecV2Bitstream(32u, 16u, 1u, 64u);
    std::vector<byte> rgba(32u * 16u * mdec::kRgbaChannels, byte{0});
    REQUIRE(mdec::DecodeFrame(bs, 32u, 16u, rgba).has_value());
    const u8 r0 = std::to_integer<u8>(rgba[0]);
    CHECK((r0 > 128u && std::to_integer<u8>(rgba[1]) == r0 && std::to_integer<u8>(rgba[2]) == r0 &&
           rgba[3] == byte{255}));
    CHECK_FALSE(mdec::DecodeFrame(bs, 32u, 16u, std::span{rgba}.first(16u)).has_value());

    // IDCT SIMD vs scalar (single-col, DC-only cols, 128 randomized sparse/dense blocks).
    using namespace mdec::detail;
    auto check_idct = [](const Block& coeff, u8 cols, u64 col_rows) {
        Block simd_out{};
        Block scalar_out{};
        Idct2d(coeff, cols, col_rows, simd_out);
        Idct2dScalar(coeff, cols, col_rows, scalar_out);
        CHECK(simd_out == scalar_out);
    };
    {
        Block c1{};
        Block c2{};
        u64 r1 = 0u;
        u64 r2 = 0u;
        u8 cols2 = 0u;
        for (usize i = 0u; i < 8u; ++i) {
            c1[i * 8u] =
                static_cast<i16>(i % 2u == 0u ? 1900 - static_cast<i32>(i) * 210 : -1850 + static_cast<i32>(i) * 190);
            r1 |= u64{1} << i;
            c2[i] = static_cast<i16>((i % 2u == 0u ? 1 : -1) * (400 + static_cast<i32>(i) * 173));
            cols2 |= static_cast<u8>(1u << i);
            r2 |= u64{1} << (i * 8u);
        }
        check_idct(c1, 1u, r1);
        check_idct(c2, cols2, r2);
    }
    u64 rng = 0x9E3779B97F4A7C15ULL;
    auto next_u32 = [&]() noexcept -> u32 {
        rng ^= rng >> 12u;
        rng ^= rng << 25u;
        rng ^= rng >> 27u;
        return static_cast<u32>((rng * 0x2545F4914F6CDD1DULL) >> 32u);
    };
    for (i32 trial = 0; trial < 128; ++trial) {
        Block coeff{};
        u8 cols = 0u;
        u64 col_rows = 0u;
        const u32 density = static_cast<u32>(trial % 4) + 1u;
        for (usize pos = 0u; pos < 64u; ++pos) {
            if ((next_u32() % density) != 0u) continue;
            const i32 val = static_cast<i32>(next_u32() % 4095u) - 2047;
            if (val == 0) continue;
            coeff[pos] = static_cast<i16>(val);
            cols |= static_cast<u8>(1u << (pos & 7u));
            col_rows |= u64{1} << ((pos & 7u) * 8u + (pos >> 3u));
        }
        if (cols != 0u) check_idct(coeff, cols, col_rows);
    }

    // YCbCr RGBA8 & RGB24 SIMD vs scalar.
    Block y_blk{};
    Block cr_blk{};
    Block cb_blk{};
    for (usize iter = 0u; iter < 64u; ++iter) {
        for (usize i = 0u; i < kBlockSize; ++i) {
            y_blk[i] = static_cast<i16>(static_cast<i32>((iter * 37u + i * 19u) & 0xFFu) - 128);
            cr_blk[i] = static_cast<i16>(static_cast<i32>((iter * 53u + i * 11u) & 0xFFu) - 128);
            cb_blk[i] = static_cast<i16>(static_cast<i32>((iter * 71u + i * 23u) & 0xFFu) - 128);
        }
        const bool cr_dc = (iter & 1u) != 0u;
        const bool cb_dc = (iter & 2u) != 0u;
        const usize c_off = ((iter & 4u) != 0u ? 32u : 0u) + ((iter & 8u) != 0u ? 4u : 0u);
        std::array<byte, kBlockSize * 4u> rgba_sc{};
        std::array<byte, kBlockSize * 4u> rgba_sm{};
        std::array<byte, kBlockSize * 3u> rgb_sc{};
        std::array<byte, kBlockSize * 3u> rgb_sm{};
        ConvertYcbcrSubblockRgba8Scalar(rgba_sc.data(), kBlockDim * 4u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                        cb_blk[0], c_off, y_blk);
        ConvertYcbcrSubblockRgba8Simd(rgba_sm.data(), kBlockDim * 4u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                      cb_blk[0], c_off, y_blk);
        ConvertYcbcrSubblockRgb24Scalar(rgb_sc.data(), kBlockDim * 3u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                        cb_blk[0], c_off, y_blk);
        ConvertYcbcrSubblockRgb24Simd(rgb_sm.data(), kBlockDim * 3u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0], cb_blk[0],
                                      c_off, y_blk);
        CHECK((rgba_sm == rgba_sc && rgb_sm == rgb_sc));
    }
}

TEST_CASE("bof3::assets::codecs::str StreamDemuxer framing, multi-chunk, and malformed sectors") {
    const auto bs = MakeValidMdecV2Bitstream(16u, 16u, 1u, 48u);
    const auto v1 = MakeStrVideoSector2336(1u, 16u, 16u, bs);
    const auto a1 = MakeXaAudioSector(1u, xa::kCodingStereoFlag);
    const auto v2 = MakeStrVideoSector2336(2u, 16u, 16u, bs);

    // 2336-byte Mode-2 stream with interleaved audio.
    std::vector<byte> stream;
    stream.insert(stream.end(), v1.begin(), v1.end());
    stream.insert(stream.end(), a1.begin(), a1.end());
    stream.insert(stream.end(), v2.begin(), v2.end());
    io::MemorySource src2336(stream);
    str::StreamDemuxer demux;
    demux.Reset(src2336);
    CHECK(demux.Framing() == str::SectorFraming::Mode22336);
    u32 audio_cb = 0u;
    str::VideoFrameView frame{};
    REQUIRE(demux.NextFrame(frame, [&](const xa::Header&, ByteSpan) { ++audio_cb; }));
    CHECK((frame.header.frame_number == 1u && audio_cb == 0u));
    std::vector<byte> rgba(16u * 16u * 4u, byte{0});
    REQUIRE(mdec::DecodeFrame(frame.bitstream, frame.header.width, frame.header.height, rgba).has_value());
    str::FrameHeader hdr2{};
    const auto dec2 = demux.DecodeNextFrame(
        hdr2, rgba, str::AudioSectorSink{&audio_cb, [](void* c, const xa::Header&, ByteSpan) noexcept {
                                             ++*static_cast<u32*>(c);
                                         }});
    REQUIRE((dec2.has_value() && *dec2));
    CHECK((hdr2.frame_number == 2u && audio_cb == 1u && demux.AudioSectorsDemuxed() == 1u));
    CHECK_FALSE(demux.NextFrame(frame));
    CHECK(demux.HasEnded());

    // Raw 2352-byte and stripped 2048-byte ISO streams.
    constexpr std::array<byte, 12> kSync = {byte{0},    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
                                            byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0}};
    std::vector<byte> raw(str::kRawSectorBytes, byte{0});
    std::vector<byte> iso(str::kIsoSectorBytes, byte{0});
    std::memcpy(raw.data(), kSync.data(), kSync.size());
    std::memcpy(raw.data() + str::kRawHeaderBytes, v1.data(), str::kSectorBytes);
    std::memcpy(iso.data(), v1.data() + xa::kSubheaderBytes, str::kIsoSectorBytes);
    for (const auto& [buf, expected_framing] :
         {std::pair{&raw, str::SectorFraming::Raw2352}, std::pair{&iso, str::SectorFraming::Iso2048}}) {
        io::MemorySource s(*buf);
        demux.Reset(s);
        CHECK(demux.Framing() == expected_framing);
        REQUIRE(demux.NextFrame(frame));
        CHECK(frame.header.frame_number == 1u);
    }

    // Malformed sectors + valid 2-chunk frame assembly.
    str::StreamDemuxer d2;
    auto oversized = MakeStrVideoSector2336(1u, 16u, 16u, bs);
    PutLe32(oversized, xa::kSubheaderBytes + 12u, static_cast<u32>(str::kMaxFrameBytes + 1u));
    CHECK_FALSE(d2.FeedSector(oversized, frame));
    auto zero_chunks = MakeStrVideoSector2336(2u, 16u, 16u, bs);
    PutLe16(zero_chunks, xa::kSubheaderBytes + 6u, 0u);
    CHECK_FALSE(d2.FeedSector(zero_chunks, frame));
    auto orphan = MakeStrVideoSector2336(3u, 16u, 16u, bs);
    PutLe16(orphan, xa::kSubheaderBytes + 4u, 1u);
    PutLe16(orphan, xa::kSubheaderBytes + 6u, 2u);
    CHECK_FALSE(d2.FeedSector(orphan, frame));
    CHECK(d2.FramesDemuxed() == 0u);

    constexpr usize kTwoChunkBytes = str::kChunkPayloadBytes + 64u;
    std::vector<byte> payload(kTwoChunkBytes, byte{0x5A});
    auto mk_chunk = [&](u16 idx, ByteSpan slice) {
        auto c = MakeStrVideoSector2336(4u, 16u, 16u, slice);
        PutLe16(c, xa::kSubheaderBytes + 4u, idx);
        PutLe16(c, xa::kSubheaderBytes + 6u, 2u);
        PutLe32(c, xa::kSubheaderBytes + 12u, static_cast<u32>(kTwoChunkBytes));
        return c;
    };
    CHECK_FALSE(d2.FeedSector(mk_chunk(0u, ByteSpan{payload}.first(str::kChunkPayloadBytes)), frame));
    REQUIRE(d2.FeedSector(mk_chunk(1u, ByteSpan{payload}.subspan(str::kChunkPayloadBytes)), frame));
    CHECK((frame.header.frame_number == 4u && frame.bitstream.size() == kTwoChunkBytes &&
           d2.PeakBitstreamBytes() >= kTwoChunkBytes));
}

TEST_CASE("bof3::assets::codecs::xa 8-bit mono and stereo decode at 37.8kHz and 18.9kHz") {
    constexpr usize kExpected8BitSamples = 2016u;
    constexpr u8 kFilter1Shift2 = 0x12u;
    constexpr u8 kShiftClampedHigh = 0x1Fu;
    constexpr u8 kShiftClampedMax = 0x18u;

    // 8-bit mono 37.8 kHz + predictor continuity across consecutive sectors.
    const auto mono37 = MakeXa8BitAudioSector(1u, 0u, kFilter1Shift2, 0x20u);
    const auto mono37_hdr = xa::ParseHeader(mono37);
    REQUIRE(mono37_hdr.has_value());
    CHECK((mono37_hdr->IsAudio() && mono37_hdr->Is8Bit() && !mono37_hdr->IsStereo() &&
           mono37_hdr->SampleRateHz() == xa::kFullSampleRateHz));

    xa::PredictorState st_mono{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_m1{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_m2_cont{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_m2_fresh{};
    REQUIRE(xa::DecodeSector(mono37, st_mono, pcm_m1).value_or(0u) == kExpected8BitSamples);
    CHECK(std::ranges::any_of(pcm_m1, [](i16 v) { return v != 0; }));
    CHECK((st_mono.prev1[0] != 0 || st_mono.prev2[0] != 0));

    const auto mono37_next = MakeXa8BitAudioSector(1u, 0u, kFilter1Shift2, 0x35u);
    REQUIRE(xa::DecodeSector(mono37_next, st_mono, pcm_m2_cont).value_or(0u) == kExpected8BitSamples);
    xa::PredictorState st_fresh{};
    REQUIRE(xa::DecodeSector(mono37_next, st_fresh, pcm_m2_fresh).value_or(0u) == kExpected8BitSamples);
    CHECK(pcm_m2_cont != pcm_m2_fresh);

    // 8-bit stereo 37.8 kHz + distinct L/R channels + consecutive sector predictor continuity.
    const auto stereo37 = MakeXa8BitAudioSector(2u, xa::kCodingStereoFlag, kFilter1Shift2, 0x18u);
    const auto stereo37_hdr = xa::ParseHeader(stereo37);
    REQUIRE(stereo37_hdr.has_value());
    CHECK(
        (stereo37_hdr->Is8Bit() && stereo37_hdr->IsStereo() && stereo37_hdr->SampleRateHz() == xa::kFullSampleRateHz));

    xa::PredictorState st_stereo{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_s1{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_s2_cont{};
    std::array<i16, xa::kMaxSectorSamples8Bit> pcm_s2_fresh{};
    REQUIRE(xa::DecodeSector(stereo37, st_stereo, pcm_s1).value_or(0u) == kExpected8BitSamples);
    bool lr_differ = false;
    for (usize i = 0u; i + 1u < kExpected8BitSamples; i += 2u) {
        if (pcm_s1[i] != pcm_s1[i + 1u]) {
            lr_differ = true;
            break;
        }
    }
    CHECK(lr_differ);
    CHECK((st_stereo.prev1[0] != 0 && st_stereo.prev1[1] != 0));
    REQUIRE(xa::DecodeSector(stereo37, st_stereo, pcm_s2_cont).value_or(0u) == kExpected8BitSamples);
    xa::PredictorState st_stereo_fresh{};
    REQUIRE(xa::DecodeSector(stereo37, st_stereo_fresh, pcm_s2_fresh).value_or(0u) == kExpected8BitSamples);
    CHECK(pcm_s2_cont != pcm_s2_fresh);

    // 8-bit mono & stereo at 18.9 kHz (half-rate).
    const auto mono18 = MakeXa8BitAudioSector(3u, xa::kCodingHalfRateFlag, kFilter1Shift2, 0x24u);
    const auto stereo18 = MakeXa8BitAudioSector(4u, static_cast<u8>(xa::kCodingStereoFlag | xa::kCodingHalfRateFlag),
                                                kFilter1Shift2, 0x28u);
    CHECK(xa::ParseHeader(mono18)->SampleRateHz() == xa::kHalfSampleRateHz);
    CHECK(xa::ParseHeader(stereo18)->SampleRateHz() == xa::kHalfSampleRateHz);
    xa::PredictorState st_half{};
    CHECK(xa::DecodeSector(mono18, st_half, pcm_m1).value_or(0u) == kExpected8BitSamples);
    CHECK(xa::DecodeSector(stereo18, st_half, pcm_s1).value_or(0u) == kExpected8BitSamples);

    // Shift > 8 clamps to 8 in 8-bit mode, and undersized output buffers are rejected.
    const auto hi_shift = MakeXa8BitAudioSector(1u, 0u, kShiftClampedHigh, 0x40u);
    const auto max_shift = MakeXa8BitAudioSector(1u, 0u, kShiftClampedMax, 0x40u);
    xa::PredictorState st_hi{};
    xa::PredictorState st_max{};
    REQUIRE(xa::DecodeSector(hi_shift, st_hi, pcm_m1).value_or(0u) == kExpected8BitSamples);
    REQUIRE(xa::DecodeSector(max_shift, st_max, pcm_m2_fresh).value_or(0u) == kExpected8BitSamples);
    CHECK(pcm_m1 == pcm_m2_fresh);
    CHECK_FALSE(xa::DecodeSector(mono37, st_hi, std::span<i16>{pcm_m1}.first(kExpected8BitSamples - 1u)).has_value());
}
