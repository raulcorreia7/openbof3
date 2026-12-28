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
#include <span>
#include <vector>

namespace {

using namespace core;
namespace adpcm = bof3::assets::codecs::adpcm;
namespace mdec = bof3::assets::codecs::mdec;
namespace str = bof3::assets::codecs::str;
namespace xa = bof3::assets::codecs::xa;

void PutLe16(std::vector<byte>& dst, usize off, u16 v) {
    dst[off] = static_cast<byte>(v & 0xFFu);
    dst[off + 1u] = static_cast<byte>(v >> 8u);
}

void PutLe32(std::vector<byte>& dst, usize off, u32 v) {
    dst[off] = static_cast<byte>(v & 0xFFu);
    dst[off + 1u] = static_cast<byte>((v >> 8u) & 0xFFu);
    dst[off + 2u] = static_cast<byte>((v >> 16u) & 0xFFu);
    dst[off + 3u] = static_cast<byte>((v >> 24u) & 0xFFu);
}

// Encodes a valid PS1 MDEC v2 DC-only bitstream for `mb_cols * mb_rows` macroblocks (6 blocks each).
std::vector<byte> MakeValidMdecV2Bitstream(u16 width, u16 height, u16 qscale, u32 y_dc10) {
    const usize mb_cols = (usize{width} + 15u) / 16u;
    const usize mb_rows = (usize{height} + 15u) / 16u;
    const usize total_blocks = mb_cols * mb_rows * 6u;

    std::vector<u16> words;
    u32 bit_buf = 0u;
    u32 bit_count = 0u;
    const auto push_bits = [&](u32 value, u32 count) {
        bit_buf = (bit_buf << count) | (value & ((1u << count) - 1u));
        bit_count += count;
        while (bit_count >= 16u) {
            bit_count -= 16u;
            words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
        }
    };

    for (usize b = 0u; b < total_blocks; ++b) {
        const bool is_luma = (b % 6u) >= 2u;
        push_bits(is_luma ? (y_dc10 & 0x3FFu) : 0u, 10u);
        push_bits(0x02u, 2u); // EOB ('10')
    }
    if (bit_count > 0u) {
        words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));
    }

    std::vector<byte> out(mdec::kHeaderBytes + words.size() * 2u, byte{0});
    PutLe16(out, 0u, static_cast<u16>(words.size()));
    PutLe16(out, 2u, str::kFrameMagic);
    PutLe16(out, 4u, qscale);
    PutLe16(out, 6u, 2u); // MDEC v2
    for (usize i = 0u; i < words.size(); ++i) {
        PutLe16(out, mdec::kHeaderBytes + i * 2u, words[i]);
    }
    return out;
}

std::vector<byte> MakeXaAudioSector(u8 channel, u8 coding) {
    std::vector<byte> sec(xa::kSectorBytes, byte{0});
    sec[0] = byte{1};
    sec[1] = static_cast<byte>(channel);
    sec[2] = static_cast<byte>(xa::kSubmodeAudioFlag | xa::kSubmodeForm2Flag);
    sec[3] = static_cast<byte>(coding);
    std::memcpy(sec.data() + 4u, sec.data(), 4u);
    sec[8u + 4u] = byte{0x02};
    sec[8u + 5u] = byte{0x02};
    for (usize s = 0u; s < xa::kSamplesPerBlock; ++s) {
        sec[8u + 16u + s * 4u] = byte{0x75};
    }
    return sec;
}

std::vector<byte> MakeStrVideoSector2336(u32 frame_num, u16 width, u16 height, ByteSpan bitstream) {
    std::vector<byte> sec(str::kSectorBytes, byte{0});
    sec[0] = byte{1};
    sec[1] = byte{1};
    sec[2] = static_cast<byte>(xa::kSubmodeVideoFlag);
    sec[3] = byte{0};
    std::memcpy(sec.data() + 4u, sec.data(), 4u);

    constexpr usize kDataOff = xa::kSubheaderBytes;
    PutLe32(sec, kDataOff + 0u, str::kSectorMagic);
    PutLe16(sec, kDataOff + 4u, 0u);
    PutLe16(sec, kDataOff + 6u, 1u);
    PutLe32(sec, kDataOff + 8u, frame_num);
    PutLe32(sec, kDataOff + 12u, static_cast<u32>(bitstream.size()));
    PutLe16(sec, kDataOff + 16u, width);
    PutLe16(sec, kDataOff + 18u, height);
    PutLe16(sec, kDataOff + 20u, 1u);
    PutLe16(sec, kDataOff + 22u, str::kFrameMagic);
    PutLe16(sec, kDataOff + 26u, 2u);
    std::memcpy(sec.data() + kDataOff + str::kVideoHeaderBytes, bitstream.data(), bitstream.size());
    return sec;
}

} // namespace

TEST_CASE("bof3::assets::codecs::adpcm DecodeBlock enforces bit-exact filter and shift clamping") {
    std::array<byte, adpcm::kBlockBytes> invalid_hdr{};
    invalid_hdr[0] = byte{0x7F}; // filter 7 -> 0, shift 15 -> 9
    for (usize i = 0u; i < 14u; ++i) invalid_hdr[2u + i] = (i & 1u) == 0u ? byte{0x77} : byte{0x99};

    auto clamped_hdr = invalid_hdr;
    clamped_hdr[0] = byte{0x09};

    adpcm::PredictorState st_a{1234, -567};
    adpcm::PredictorState st_b{1234, -567};
    std::array<i16, adpcm::kBlockSamples> out_a{};
    std::array<i16, adpcm::kBlockSamples> out_b{};

    adpcm::DecodeBlock(invalid_hdr, st_a, out_a);
    adpcm::DecodeBlock(clamped_hdr, st_b, out_b);
    CHECK(st_a.prev1 == st_b.prev1);
    CHECK(st_a.prev2 == st_b.prev2);
    CHECK(out_a == out_b);
    CHECK(std::ranges::any_of(out_a, [](i16 v) { return v != 0; }));
}

TEST_CASE("bof3::assets::codecs::adpcm DecodeBlock matches reference math across all filters and shifts") {
    constexpr std::array<i32, 5> kPos = {0, 60, 115, 98, 122};
    constexpr std::array<i32, 5> kNeg = {0, 0, -52, -55, -60};

    std::array<byte, adpcm::kBlockBytes> blk{};
    for (usize i = 0u; i < 14u; ++i) {
        blk[2u + i] = static_cast<byte>(((i * 5u + 3u) << 4u) | ((i * 7u + 1u) & 0x0Fu));
    }

    for (u8 filter = 0u; filter <= 4u; ++filter) {
        for (u8 shift = 0u; shift <= 12u; ++shift) {
            blk[0] = static_cast<byte>((filter << 4u) | shift);
            adpcm::PredictorState got_state{12000, -14000};
            std::array<i16, adpcm::kBlockSamples> got{};
            adpcm::DecodeBlock(blk, got_state, got);

            i32 p1 = 12000;
            i32 p2 = -14000;
            std::array<i16, adpcm::kBlockSamples> ref{};
            for (usize i = 0u; i < 14u; ++i) {
                const u8 pk = std::to_integer<u8>(blk[2u + i]);
                const u16 lo = static_cast<u16>(pk & 0x0Fu);
                const i32 s0 = std::clamp((static_cast<i32>(static_cast<i16>(lo << 12u)) >> shift) +
                                              ((p1 * kPos[filter]) >> 6) + ((p2 * kNeg[filter]) >> 6),
                                          -32768, 32767);
                ref[i * 2u] = static_cast<i16>(s0);
                p2 = p1;
                p1 = s0;

                const u16 hi = static_cast<u16>(pk >> 4u);
                const i32 s1 = std::clamp((static_cast<i32>(static_cast<i16>(hi << 12u)) >> shift) +
                                              ((p1 * kPos[filter]) >> 6) + ((p2 * kNeg[filter]) >> 6),
                                          -32768, 32767);
                ref[i * 2u + 1u] = static_cast<i16>(s1);
                p2 = p1;
                p1 = s1;
            }
            CHECK(got == ref);
            CHECK(got_state.prev1 == static_cast<i16>(p1));
            CHECK(got_state.prev2 == static_cast<i16>(p2));
        }
    }
}

TEST_CASE("bof3::assets::codecs::xa ParseHeader and DecodeSector decode stereo and mono 4-bit XA") {
    const auto stereo_sec = MakeXaAudioSector(2u, xa::kCodingStereoFlag);
    const auto hdr = xa::ParseHeader(stereo_sec);
    REQUIRE(hdr.has_value());
    CHECK(hdr->channel == 2u);
    CHECK(hdr->IsAudio());
    CHECK(hdr->IsStereo());
    CHECK(hdr->SampleRateHz() == xa::kFullSampleRateHz);

    xa::PredictorState state{};
    std::array<i16, xa::kMaxSectorSamples> pcm{};
    const auto decoded = xa::DecodeSector(stereo_sec, state, pcm);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == xa::kMaxSectorSamples);
    CHECK(std::ranges::any_of(pcm, [](i16 v) { return v != 0; }));

    // Corrupted subheader copy must fail cleanly.
    auto bad_sec = stereo_sec;
    bad_sec[5] = byte{0xFF};
    CHECK_FALSE(xa::ParseHeader(bad_sec).has_value());
    CHECK_FALSE(xa::DecodeSector(bad_sec, state, pcm).has_value());
}

TEST_CASE("bof3::assets::codecs::mdec DecodeFrame decodes bit-accurate MDEC v2 RGBA8") {
    const auto bs = MakeValidMdecV2Bitstream(32u, 16u, 1u, 64u);
    std::vector<byte> rgba(32u * 16u * mdec::kRgbaChannels, byte{0});
    const auto res = mdec::DecodeFrame(bs, 32u, 16u, rgba);
    REQUIRE(res.has_value());
    // Positive luma DC with zero chroma must yield bright grey pixels with opaque alpha.
    CHECK(std::to_integer<u8>(rgba[0]) > 128u);
    CHECK(std::to_integer<u8>(rgba[1]) == std::to_integer<u8>(rgba[0]));
    CHECK(std::to_integer<u8>(rgba[2]) == std::to_integer<u8>(rgba[0]));
    CHECK(rgba[3] == byte{255});

    // Reject buffer size mismatch.
    CHECK_FALSE(mdec::DecodeFrame(bs, 32u, 16u, std::span{rgba}.first(16u)).has_value());
}

TEST_CASE("bof3::assets::codecs::mdec Idct2d runtime SIMD matches scalar bit-exactly across sparse and dense blocks") {
    using mdec::detail::Block;
    using mdec::detail::Idct2d;
    using mdec::detail::Idct2dScalar;

    u64 rng = 0x9E3779B97F4A7C15ULL;
    const auto next_u32 = [&]() noexcept -> u32 {
        rng ^= rng >> 12u;
        rng ^= rng << 25u;
        rng ^= rng >> 27u;
        return static_cast<u32>((rng * 0x2545F4914F6CDD1DULL) >> 32u);
    };

    const auto check_case = [](const Block& coeff, u8 nonzero_cols, u64 col_rows) {
        Block simd_out{};
        Block scalar_out{};
        Idct2d(coeff, nonzero_cols, col_rows, simd_out);
        Idct2dScalar(coeff, nonzero_cols, col_rows, scalar_out);
        CHECK(simd_out == scalar_out);
    };

    // 1. Single column (col 0 only, multiple vertical frequencies including extremes).
    {
        Block coeff{};
        u64 col_rows = 0u;
        for (usize r = 0u; r < 8u; ++r) {
            coeff[r * 8u] =
                static_cast<i16>(r % 2u == 0u ? 1900 - static_cast<i32>(r) * 210 : -1850 + static_cast<i32>(r) * 190);
            col_rows |= u64{1} << r;
        }
        check_case(coeff, 1u, col_rows);
    }

    // 2. Vertical DC-only columns (rows == 1u path) mixed with multi-row columns.
    {
        Block coeff{};
        u8 cols = 0u;
        u64 col_rows = 0u;
        for (usize c = 0u; c < 8u; ++c) {
            coeff[c] = static_cast<i16>((c % 2u == 0u ? 1 : -1) * (400 + static_cast<i32>(c) * 173));
            cols |= static_cast<u8>(1u << c);
            col_rows |= u64{1} << (c * 8u);
        }
        check_case(coeff, cols, col_rows);
    }

    // 3. 128 randomized sparse, dense, and extreme-amplitude blocks (full [-2047, 2047] range).
    for (int trial = 0; trial < 128; ++trial) {
        Block coeff{};
        u8 nonzero_cols = 0u;
        u64 col_rows = 0u;
        const u32 density = static_cast<u32>(trial % 4) + 1u;
        for (usize pos = 0u; pos < 64u; ++pos) {
            if ((next_u32() % density) != 0u) continue;
            const i32 val = static_cast<i32>(next_u32() % 4095u) - 2047;
            if (val == 0) continue;
            coeff[pos] = static_cast<i16>(val);
            const usize col = pos & 7u;
            const usize row = pos >> 3u;
            nonzero_cols |= static_cast<u8>(1u << col);
            col_rows |= u64{1} << (col * 8u + row);
        }
        if (nonzero_cols != 0u) check_case(coeff, nonzero_cols, col_rows);
    }
}

TEST_CASE("bof3::assets::codecs::str StreamDemuxer handles 2336, 2352, and 2048 ByteSource framing") {
    const auto bs = MakeValidMdecV2Bitstream(16u, 16u, 1u, 48u);
    const auto v1 = MakeStrVideoSector2336(1u, 16u, 16u, bs);
    const auto a1 = MakeXaAudioSector(1u, xa::kCodingStereoFlag);
    const auto v2 = MakeStrVideoSector2336(2u, 16u, 16u, bs);

    // 1. Canonical 2336-byte Mode-2 stream
    {
        std::vector<byte> stream;
        stream.insert(stream.end(), v1.begin(), v1.end());
        stream.insert(stream.end(), a1.begin(), a1.end());
        stream.insert(stream.end(), v2.begin(), v2.end());

        io::MemorySource src(stream);
        str::StreamDemuxer demux;
        demux.Reset(src);
        CHECK(demux.Framing() == str::SectorFraming::Mode22336);

        u32 audio_callbacks = 0u;
        str::VideoFrameView frame{};
        REQUIRE(demux.NextFrame(frame, [&](const xa::Header&, ByteSpan) { ++audio_callbacks; }));
        CHECK(frame.header.frame_number == 1u);
        CHECK(audio_callbacks == 0u);

        std::vector<byte> rgba(16u * 16u * 4u, byte{0});
        REQUIRE(mdec::DecodeFrame(frame.bitstream, frame.header.width, frame.header.height, rgba).has_value());

        str::FrameHeader hdr2{};
        const auto dec2 = demux.DecodeNextFrame(
            hdr2, rgba, str::AudioSectorSink{&audio_callbacks, [](void* ctx, const xa::Header&, ByteSpan) noexcept {
                                                 ++(*static_cast<u32*>(ctx));
                                             }});
        REQUIRE(dec2.has_value());
        CHECK(*dec2);
        CHECK(hdr2.frame_number == 2u);
        CHECK(audio_callbacks == 1u);
        CHECK(demux.AudioSectorsDemuxed() == 1u);
        CHECK_FALSE(demux.NextFrame(frame));
        CHECK(demux.HasEnded());
    }

    // 2. Raw 2352-byte stream
    {
        constexpr std::array<byte, 12> kSync = {
            byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
            byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
        };
        std::vector<byte> raw(str::kRawSectorBytes, byte{0});
        std::memcpy(raw.data(), kSync.data(), kSync.size());
        std::memcpy(raw.data() + str::kRawHeaderBytes, v1.data(), str::kSectorBytes);

        io::MemorySource src(raw);
        str::StreamDemuxer demux;
        demux.Reset(src);
        CHECK(demux.Framing() == str::SectorFraming::Raw2352);
        str::VideoFrameView frame{};
        REQUIRE(demux.NextFrame(frame));
        CHECK(frame.header.frame_number == 1u);
    }

    // 3. Stripped 2048-byte ISO video sector stream
    {
        std::vector<byte> iso(str::kIsoSectorBytes, byte{0});
        std::memcpy(iso.data(), v1.data() + xa::kSubheaderBytes, str::kIsoSectorBytes);

        io::MemorySource src(iso);
        str::StreamDemuxer demux;
        demux.Reset(src);
        CHECK(demux.Framing() == str::SectorFraming::Iso2048);
        str::VideoFrameView frame{};
        REQUIRE(demux.NextFrame(frame));
        CHECK(frame.header.frame_number == 1u);
    }
}

TEST_CASE("bof3::assets::codecs::mdec YCbCr SIMD matches scalar 0-LSB across full [-128..127] range") {
    using namespace bof3::assets::codecs::mdec::detail;
    Block y_blk{};
    Block cr_blk{};
    Block cb_blk{};
    for (core::usize iter = 0u; iter < 64u; ++iter) {
        for (core::usize i = 0u; i < kBlockSize; ++i) {
            y_blk[i] = static_cast<core::i16>(static_cast<core::i32>((iter * 37u + i * 19u) & 0xFFu) - 128);
            cr_blk[i] = static_cast<core::i16>(static_cast<core::i32>((iter * 53u + i * 11u) & 0xFFu) - 128);
            cb_blk[i] = static_cast<core::i16>(static_cast<core::i32>((iter * 71u + i * 23u) & 0xFFu) - 128);
        }
        const bool cr_dc = (iter & 1u) != 0u;
        const bool cb_dc = (iter & 2u) != 0u;
        const core::usize c_off = ((iter & 4u) != 0u ? 32u : 0u) + ((iter & 8u) != 0u ? 4u : 0u);
        std::array<core::byte, kBlockSize * 4u> rgba_scalar{};
        std::array<core::byte, kBlockSize * 4u> rgba_simd{};
        ConvertYcbcrSubblockRgba8Scalar(rgba_scalar.data(), kBlockDim * 4u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                        cb_blk[0], c_off, y_blk);
        ConvertYcbcrSubblockRgba8Simd(rgba_simd.data(), kBlockDim * 4u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                      cb_blk[0], c_off, y_blk);
        CHECK(rgba_simd == rgba_scalar);

        std::array<core::byte, kBlockSize * 3u> rgb_scalar{};
        std::array<core::byte, kBlockSize * 3u> rgb_simd{};
        ConvertYcbcrSubblockRgb24Scalar(rgb_scalar.data(), kBlockDim * 3u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                        cb_blk[0], c_off, y_blk);
        ConvertYcbcrSubblockRgb24Simd(rgb_simd.data(), kBlockDim * 3u, cr_blk, cb_blk, cr_dc, cb_dc, cr_blk[0],
                                      cb_blk[0], c_off, y_blk);
        CHECK(rgb_simd == rgb_scalar);
    }
}

TEST_CASE("bof3::assets::codecs::str StreamDemuxer handles multi-chunk and malformed sectors without throwing") {
    const auto bs = MakeValidMdecV2Bitstream(16u, 16u, 1u, 128u);
    str::StreamDemuxer demux;
    str::VideoFrameView frame{};

    // Oversized frame_size (> kMaxFrameBytes) must fail cleanly under noexcept.
    auto oversized = MakeStrVideoSector2336(1u, 16u, 16u, bs);
    PutLe32(oversized, xa::kSubheaderBytes + 12u, static_cast<u32>(str::kMaxFrameBytes + 1u));
    CHECK_FALSE(demux.FeedSector(oversized, frame));
    CHECK(demux.FramesDemuxed() == 0u);

    // Zero chunk count must fail cleanly.
    auto zero_chunks = MakeStrVideoSector2336(2u, 16u, 16u, bs);
    PutLe16(zero_chunks, xa::kSubheaderBytes + 6u, 0u);
    CHECK_FALSE(demux.FeedSector(zero_chunks, frame));

    // Orphaned non-zero chunk_idx without a leading chunk 0 must fail cleanly.
    auto orphan = MakeStrVideoSector2336(3u, 16u, 16u, bs);
    PutLe16(orphan, xa::kSubheaderBytes + 4u, 1u);
    PutLe16(orphan, xa::kSubheaderBytes + 6u, 2u);
    CHECK_FALSE(demux.FeedSector(orphan, frame));

    // Valid 2-chunk frame assembles cleanly into reusable non-throwing buffer.
    constexpr usize kTwoChunkBytes = str::kChunkPayloadBytes + 64u;
    std::vector<byte> payload(kTwoChunkBytes, byte{0x5A});
    auto chunk0 = MakeStrVideoSector2336(4u, 16u, 16u, ByteSpan{payload}.first(str::kChunkPayloadBytes));
    PutLe16(chunk0, xa::kSubheaderBytes + 4u, 0u);
    PutLe16(chunk0, xa::kSubheaderBytes + 6u, 2u);
    PutLe32(chunk0, xa::kSubheaderBytes + 12u, static_cast<u32>(kTwoChunkBytes));

    auto chunk1 = MakeStrVideoSector2336(4u, 16u, 16u, ByteSpan{payload}.subspan(str::kChunkPayloadBytes));
    PutLe16(chunk1, xa::kSubheaderBytes + 4u, 1u);
    PutLe16(chunk1, xa::kSubheaderBytes + 6u, 2u);
    PutLe32(chunk1, xa::kSubheaderBytes + 12u, static_cast<u32>(kTwoChunkBytes));

    CHECK_FALSE(demux.FeedSector(chunk0, frame));
    REQUIRE(demux.FeedSector(chunk1, frame));
    CHECK(frame.header.frame_number == 4u);
    CHECK(frame.bitstream.size() == kTwoChunkBytes);
    CHECK(demux.PeakBitstreamBytes() >= kTwoChunkBytes);
}
