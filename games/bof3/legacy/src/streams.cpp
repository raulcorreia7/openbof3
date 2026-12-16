#include "streams.hpp"

#include <content/retail/str.hpp>
#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace bof3::legacy {
namespace {

using content::retail::XaSector;
using engine::client::AudioClip;
using engine::sim::RenderImage;

// GAME + 0x12c98 calls the XA player with scenario cue 9. SLUS + 0xcd744
// advances a second word and changes channel at each high-bit boundary.
// The player ends 150 physical sectors before the following cue boundary.
u32 gene_duration(const DiscCueReader& disc, const DiscFileEntry& file) {
    using foundation::base::read_le;
    const auto exe = disc.read_file("slus_004.22");
    if (!exe) throw std::runtime_error(exe.error());
    const ByteSpan data{*exe};
    const auto number = read_le<u32>(data, 0xed230);
    if (!number || (file.lba != 0u && read_le<u32>(data, 0xec444 + usize{*number} * 4) != file.lba))
        throw std::runtime_error("scenario XA file mismatch");
    usize offset = 0xed9c4;
    u32 channel = 0;
    for (u32 cue = 0; cue < 9; ++cue) {
        if (read_le<u16>(data, offset).value() & 0x8000u) {
            ++channel;
            offset += 2;
        }
        offset += 2;
    }
    const u32 first = read_le<u16>(data, offset).value() & 0x7fffu;
    const u32 end = read_le<u16>(data, offset + 2).value() & 0x7fffu;
    if (channel != 2 || first || end != 90 || file.size / 2048 < end * 8)
        throw std::runtime_error("unexpected scenario XA cue 9");
    return end * 8 - 150;
}

// Decode each interleaved XA channel with its own continuous predictor history.
// https://psx-spx.consoledev.net/cdromformat/
class XaDecoder {
public:
    void append(const XaSector& sector) {
        if ((sector.coding & 0x10) != 0) throw std::runtime_error("unsupported 8-bit XA stream");
        const bool stereo = (sector.coding & 1) != 0;
        const u32 rate = (sector.coding & 4) != 0 ? 18900 : 37800;
        const auto data = ByteSpan{sector.data};
        for (usize i = 0; i < 18; ++i) {
            const auto group = data.subspan(i * 128, 128);
            for (usize j = 0; j < 8; j += stereo ? 2u : 1u) decode_pair(group, j, stereo, rate);
        }
    }

    AudioClip clip;

private:
    std::array<AdpcmHistory, 2> history_{};
    u32 phase_ = 0;
    Vec2 previous_{};

    f32 sample(ByteSpan group, usize block, usize channel, usize index) {
        const u8 header = std::to_integer<u8>(group[4 + block]);
        const i32 packed = std::to_integer<i32>(group[16 + index * 4 + block / 2]);
        return history_[channel].decode((packed >> ((block % 2) * 4)) & 15, header & 63);
    }

    void decode_pair(ByteSpan group, usize block, bool stereo, u32 rate) {
        for (usize i = 0; i < 28; ++i) {
            const f32 left = sample(group, block, 0, i);
            const Vec2 pair{left, stereo ? sample(group, block + 1, 1, i) : left};
            phase_ += clip.sample_rate;
            while (phase_ >= rate) {
                phase_ -= rate;
                const f32 t = 1.0f - static_cast<f32>(phase_) / static_cast<f32>(clip.sample_rate);
                clip.pcm_interleaved.push_back(std::lerp(previous_.x, pair.x, t));
                clip.pcm_interleaved.push_back(std::lerp(previous_.y, pair.y, t));
            }
            previous_ = pair;
        }
    }
};

// Built-in 100% permissive PS1 STR/MDEC v2 bitstream + 8x8 IDCT + YCbCr->RGBA decoder.
// Standard PS1 MDEC specification (https://psx-spx.consoledev.net/macroblockdecodermdec/).
class MdecDecoder {
public:
    MdecDecoder(u16 width, u16 height) : width_(width), height_(height) {}

    RenderImage decode(ByteSpan bytes) const {
        if (bytes.size() < 8u) throw std::runtime_error("truncated MDEC frame");
        const u16 qscale = rd16(bytes, 4u);
        const u16 version = rd16(bytes, 6u);
        if (qscale > 63) throw std::runtime_error("invalid MDEC quantizer");
        if (version != 2u) throw std::runtime_error("unsupported MDEC bitstream version");

        BitReader bits(bytes.subspan(8u));
        RenderImage image{};
        image.width = width_;
        image.height = height_;
        image.rgba.assign(usize{width_} * height_ * 4u, byte{255});

        const u32 mb_w = (u32{width_} + 15u) / 16u;
        const u32 mb_h = (u32{height_} + 15u) / 16u;

        std::array<i16, 64> cr{};
        std::array<i16, 64> cb{};
        std::array<std::array<i16, 64>, 4> y_blk{};

        // PS1 MDEC macroblocks are ordered top-to-bottom, left-to-right (column-major).
        for (u32 mx = 0; mx < mb_w; ++mx) {
            for (u32 my = 0; my < mb_h; ++my) {
                decode_block(bits, qscale, cr);
                decode_block(bits, qscale, cb);
                for (auto& block : y_blk) decode_block(bits, qscale, block);
                write_macroblock(image, mx * 16u, my * 16u, cr, cb, y_blk);
            }
        }
        return image;
    }

private:
    static constexpr std::array<u8, 64> kZigZag = {
        0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
        41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
        30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
    };

    static constexpr std::array<u8, 64> kQuantTable = {
        2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
        34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
        35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
    };

    struct AcVlc {
        u16 code;
        u8 bits;
        u8 run;
        i8 level;
    };

    // Standard MPEG-1/PS1 MDEC AC VLC table (non-DC coefficients).
    static constexpr std::array<AcVlc, 111> kAcTable = {{
        {0x03, 2, 0, 1},   {0x03, 3, 1, 1},   {0x04, 4, 0, 2},   {0x05, 4, 2, 1},   {0x05, 5, 0, 3},
        {0x06, 5, 4, 1},   {0x07, 5, 3, 1},   {0x04, 6, 7, 1},   {0x05, 6, 6, 1},   {0x06, 6, 1, 2},
        {0x07, 6, 5, 1},   {0x04, 7, 2, 2},   {0x05, 7, 9, 1},   {0x06, 7, 0, 4},   {0x07, 7, 8, 1},
        {0x20, 8, 13, 1},  {0x21, 8, 0, 6},   {0x22, 8, 12, 1},  {0x23, 8, 11, 1},  {0x24, 8, 3, 2},
        {0x25, 8, 1, 3},   {0x26, 8, 0, 5},   {0x27, 8, 10, 1},  {0x08, 10, 16, 1}, {0x09, 10, 5, 2},
        {0x0A, 10, 0, 7},  {0x0B, 10, 2, 3},  {0x0C, 10, 1, 4},  {0x0D, 10, 15, 1}, {0x0E, 10, 14, 1},
        {0x0F, 10, 4, 2},  {0x10, 12, 0, 11}, {0x11, 12, 8, 2},  {0x12, 12, 4, 3},  {0x13, 12, 0, 10},
        {0x14, 12, 2, 4},  {0x15, 12, 7, 2},  {0x16, 12, 21, 1}, {0x17, 12, 20, 1}, {0x18, 12, 0, 9},
        {0x19, 12, 19, 1}, {0x1A, 12, 18, 1}, {0x1B, 12, 1, 5},  {0x1C, 12, 3, 3},  {0x1D, 12, 0, 8},
        {0x1E, 12, 6, 2},  {0x1F, 12, 17, 1}, {0x10, 13, 10, 2}, {0x11, 13, 9, 2},  {0x12, 13, 5, 3},
        {0x13, 13, 3, 4},  {0x14, 13, 2, 5},  {0x15, 13, 1, 7},  {0x16, 13, 1, 6},  {0x17, 13, 0, 15},
        {0x18, 13, 0, 14}, {0x19, 13, 0, 13}, {0x1A, 13, 0, 12}, {0x1B, 13, 26, 1}, {0x1C, 13, 25, 1},
        {0x1D, 13, 24, 1}, {0x1E, 13, 23, 1}, {0x1F, 13, 22, 1}, {0x10, 14, 0, 31}, {0x11, 14, 0, 30},
        {0x12, 14, 0, 29}, {0x13, 14, 0, 28}, {0x14, 14, 0, 27}, {0x15, 14, 0, 26}, {0x16, 14, 0, 25},
        {0x17, 14, 0, 24}, {0x18, 14, 0, 23}, {0x19, 14, 0, 22}, {0x1A, 14, 0, 21}, {0x1B, 14, 0, 20},
        {0x1C, 14, 0, 19}, {0x1D, 14, 0, 18}, {0x1E, 14, 0, 17}, {0x1F, 14, 0, 16}, {0x10, 15, 0, 40},
        {0x11, 15, 0, 39}, {0x12, 15, 0, 38}, {0x13, 15, 0, 37}, {0x14, 15, 0, 36}, {0x15, 15, 0, 35},
        {0x16, 15, 0, 34}, {0x17, 15, 0, 33}, {0x18, 15, 0, 32}, {0x19, 15, 1, 14}, {0x1A, 15, 1, 13},
        {0x1B, 15, 1, 12}, {0x1C, 15, 1, 11}, {0x1D, 15, 1, 10}, {0x1E, 15, 1, 9},  {0x1F, 15, 1, 8},
        {0x10, 16, 1, 18}, {0x11, 16, 1, 17}, {0x12, 16, 1, 16}, {0x13, 16, 1, 15}, {0x14, 16, 6, 3},
        {0x15, 16, 16, 2}, {0x16, 16, 15, 2}, {0x17, 16, 14, 2}, {0x18, 16, 13, 2}, {0x19, 16, 12, 2},
        {0x1A, 16, 11, 2}, {0x1B, 16, 31, 1}, {0x1C, 16, 30, 1}, {0x1D, 16, 29, 1}, {0x1E, 16, 28, 1},
        {0x1F, 16, 27, 1},
    }};

    // A short code must never consume the prefix of a longer code. Include the
    // reserved end-of-block and escape prefixes in this invariant.
    static_assert([] {
        for (const auto& entry : kAcTable) {
            if (entry.bits < 2 || entry.bits > 16 || entry.code >= (1 << entry.bits)) return false;
            if ((entry.code >> (entry.bits - 2)) == 2) return false;
            if (entry.bits < 6 ? entry.code == 0 : (entry.code >> (entry.bits - 6)) == 1) return false;
            for (const auto& other : kAcTable) {
                if (&entry != &other && other.bits >= entry.bits &&
                    (other.code >> (other.bits - entry.bits)) == entry.code)
                    return false;
            }
        }
        return true;
    }());

    class BitReader {
    public:
        explicit BitReader(ByteSpan data) : data_(data) {}

        u32 peek(u32 n) {
            while (bits_left_ < n && word_idx_ * 2u + 1u < data_.size()) {
                const u32 w = rd16(data_, word_idx_ * 2u);
                ++word_idx_;
                buf_ = (buf_ << 16u) | w;
                bits_left_ += 16u;
            }
            if (bits_left_ < n) throw std::runtime_error("truncated MDEC code");
            return static_cast<u32>((buf_ >> (bits_left_ - n)) & ((u64{1} << n) - 1u));
        }

        u32 read(u32 n) {
            const u32 value = peek(n);
            bits_left_ -= n;
            return value;
        }

    private:
        ByteSpan data_;
        usize word_idx_ = 0;
        u64 buf_ = 0;
        u32 bits_left_ = 0;
    };

    static u16 rd16(ByteSpan data, usize off) noexcept {
        return static_cast<u16>(std::to_integer<u8>(data[off]) |
                                (static_cast<u16>(std::to_integer<u8>(data[off + 1u])) << 8u));
    }

    static i32 sign_extend_10(u32 v) noexcept {
        return (v & 0x200u) != 0u ? static_cast<i32>(v | ~0x3FFu) : static_cast<i32>(v & 0x3FFu);
    }

    // Q15 cosine basis, floor(32768 * cos((2x+1)u*pi/16)), with DC scaled by 1/sqrt(2).
    static constexpr std::array<i16, 64> kBasis = {
        23170,  23170,  23170,  23170, 23170, 23170,  23170,  23170,  32138,  27245,  18204,  6392,   -6393,
        -18205, -27246, -32139, 30273, 12539, -12540, -30274, -30274, -12540, 12539,  30273,  27245,  -6393,
        -32139, -18205, 18204,  32138, 6392,  -27246, 23170,  -23171, -23171, 23170,  23170,  -23171, -23171,
        23170,  18204,  -32139, 6392,  27245, -27246, -6393,  32138,  -18205, 12539,  -30274, 30273,  -12540,
        -12540, 30273,  -30274, 12539, 6392,  -18205, 27245,  -32139, 32138,  -27246, 18204,  -6393};

    static i32 wrap_signed(i32 value, i32 bits) {
        const auto sign = 1 << (bits - 1);
        return ((value + sign) & (2 * sign - 1)) - sign;
    }

    // Each pass transposes the result. Hardware truncates every product before summing,
    // with different precision on the two axes. A float IDCT loses the dark fade levels.
    using Block = std::array<i16, 64>;
    static Block transform(const Block& input, bool vertical) {
        Block result{};
        for (usize column = 0; column < 8; ++column) {
            std::array<i32, 8> sums{};
            for (usize frequency = 0; frequency < 8; ++frequency) {
                const i32 value = input[frequency * 8 + column];
                if (!value) continue;
                for (usize x = 0; x < 8; ++x) {
                    const i32 scale = kBasis[frequency * 8 + x] >> (vertical ? 3 : 4);
                    sums[x] += (value * scale) >> 7;
                }
            }
            for (usize x = 0; x < 8; ++x) {
                result[column * 8 + x] =
                    static_cast<i16>(vertical ? wrap_signed(sums[x] >> 4, 13)
                                              : std::clamp((wrap_signed(sums[x], 17) + 128) >> 8, -128, 127));
            }
        }
        return result;
    }

    static i16 coefficient(i32 level, usize pos, u16 qscale) {
        if (!qscale) return static_cast<i16>(level * 4);
        i32 magnitude = std::abs(level) * kQuantTable[pos];
        if (pos) magnitude = (magnitude * qscale + (level < 0 ? 7 : 4)) >> 3;
        const i32 odd = std::clamp(magnitude * 2 - 1, 0, 2047);
        return static_cast<i16>(level < 0 ? -odd : odd);
    }

    static AcVlc read_ac(BitReader& bits) {
        for (const auto& entry : kAcTable) {
            if (bits.peek(entry.bits) != entry.code) continue;
            bits.read(entry.bits);
            return entry;
        }
        throw std::runtime_error("invalid MDEC coefficient code");
    }

    static void decode_block(BitReader& bits, u16 qscale, Block& output) {
        Block coeff{};
        coeff[0] = coefficient(sign_extend_10(bits.read(10)), 0, qscale);
        usize idx = 0;
        // The compressed v2 stream has a mandatory two-bit terminator. Padding words
        // belong to the expanded run-level stream and cannot be skipped here.
        while (bits.peek(2) != 2) {
            u32 run = 0;
            i32 level = 0;
            if (bits.peek(6) == 1) {
                bits.read(6);
                run = bits.read(6);
                level = sign_extend_10(bits.read(10));
            } else {
                const auto code = read_ac(bits);
                run = code.run;
                level = bits.read(1) ? -code.level : code.level;
            }
            idx += run + 1;
            if (idx >= coeff.size()) throw std::runtime_error("MDEC coefficient outside block");
            const usize pos = qscale ? kZigZag[idx] : idx;
            coeff[pos] = coefficient(level, pos, qscale);
        }
        bits.read(2);
        output = transform(transform(coeff, true), false);
    }

    static byte channel(i32 luma, i32 chroma) {
        const auto value = (wrap_signed(luma * 256 + chroma, 17) + 128) >> 8;
        return static_cast<byte>(std::clamp(value + 128, 0, 255));
    }

    static void write_macroblock(RenderImage& image, u32 bx, u32 by, const std::array<i16, 64>& cr,
                                 const std::array<i16, 64>& cb, const std::array<std::array<i16, 64>, 4>& y_blk) {
        for (u32 ly = 0; ly < 16u; ++ly) {
            const u32 py = by + ly;
            if (py >= image.height) continue;
            for (u32 lx = 0; lx < 16u; ++lx) {
                const u32 px = bx + lx;
                if (px >= image.width) continue;
                const usize sub = (ly >= 8u ? 2u : 0u) + (lx >= 8u ? 1u : 0u);
                const i32 luma = y_blk[sub][(ly & 7u) * 8u + (lx & 7u)];
                const i32 blue = cb[(ly >> 1u) * 8u + (lx >> 1u)];
                const i32 red = cr[(ly >> 1u) * 8u + (lx >> 1u)];
                const usize dst = (usize{py} * image.width + px) * 4u;
                image.rgba[dst] = channel(luma, 359 * red);
                image.rgba[dst + 1u] = channel(luma, -88 * blue + ((-183 * red) & ~31));
                image.rgba[dst + 2u] = channel(luma, 454 * blue);
                image.rgba[dst + 3u] = byte{255};
            }
        }
    }

    u16 width_ = 0;
    u16 height_ = 0;
};

void decode_frames(ByteSpan raw, std::vector<RenderImage>& frames, f32& fps) {
    const auto movie = content::retail::parse_str(raw);
    const auto& first = movie.frames().front();
    const u64 pixels = static_cast<u64>(first.width) * first.height;
    if (pixels * movie.frames().size() > 256u * 1024u * 1024u / 4u)
        throw std::runtime_error("movie exceeds RGBA budget");
    MdecDecoder decoder(first.width, first.height);
    frames.reserve(movie.frames().size());
    for (usize i = 0; i < movie.frames().size(); ++i) frames.push_back(decoder.decode(movie.frame_bytes(i)));
    // Two-speed CD playback transfers 150 sectors per second including audio.
    fps = 150.0f * static_cast<f32>(frames.size()) / static_cast<f32>(movie.sectors().size());
}

} // namespace

void index_streams(const DiscCueReader& disc, std::vector<Track>& tracks) {
    for (const auto& file : disc.list_files(".str")) {
        std::array<bool, 256> channels{};
        bool video = false;
        sectors(disc, file, [&](ByteSpan raw) {
            const auto sector = content::retail::parse_xa(raw);
            if ((sector.submode & 2) != 0) video = true;
            if ((sector.submode & 4) != 0) channels[sector.channel] = true;
        });
        if (video) {
            tracks.push_back({file.path, 0, 1, TrackKind::Movie});
            continue;
        }
        for (u32 channel = 0; channel < channels.size(); ++channel) {
            if (channels[channel] && (!video || channel == 1)) tracks.push_back({file.path, 0, channel, TrackKind::Xa});
        }
    }
}

AudioClip decode_stream(const DiscCueReader& disc, const Track& track, std::vector<RenderImage>& frames, f32& fps) {
    auto file = disc.find_file(track.path);
    if (!file) throw std::runtime_error("missing XA source");
    u32 duration = 0;
    if (track.path == "bin/sce_xa/s_xa00.str" && track.index == 2) {
        duration = gene_duration(disc, *file);
        file->size = (track.index + duration) * 2048;
    }
    XaDecoder decoder;
    std::vector<byte> video;
    sectors(disc, *file, [&](ByteSpan raw) {
        const auto sector = content::retail::parse_xa(raw);
        if (track.kind == TrackKind::Movie) video.insert(video.end(), raw.begin(), raw.end());
        if (sector.channel == track.index && (sector.submode & 4) != 0) decoder.append(sector);
    });
    if (!video.empty()) decode_frames(video, frames, fps);
    if (duration) {
        const auto count = usize{duration} * decoder.clip.sample_rate * decoder.clip.channels / 150;
        if (decoder.clip.pcm_interleaved.size() < count) throw std::runtime_error("truncated XA cue 9");
        decoder.clip.pcm_interleaved.resize(count);
    }
    return std::move(decoder.clip);
}

} // namespace bof3::legacy
