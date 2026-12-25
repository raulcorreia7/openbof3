#include <bof3/media/str_stream_player.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

namespace bof3::media {

namespace {

constexpr usize kSubheaderBytes = 8u;
constexpr usize kSubheaderCopyOffset = 4u;
constexpr u8 kSubmodeVideoFlag = 0x02u;
constexpr u8 kSubmodeAudioFlag = 0x04u;
constexpr std::array<u8, 12> kCdSyncPattern{0x00u, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
                                            0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0x00u};

[[nodiscard]] bool HasCdSync(const u8* bytes, usize size) noexcept {
    return size >= kStrRawHeaderBytes && std::memcmp(bytes, kCdSyncPattern.data(), kCdSyncPattern.size()) == 0;
}
constexpr usize kStrChunkIndexOffset = 4u;
constexpr usize kStrChunkCountOffset = 6u;
constexpr usize kStrFrameNumberOffset = 8u;
constexpr usize kStrFrameSizeOffset = 12u;
constexpr usize kStrFrameWidthOffset = 16u;
constexpr usize kStrFrameHeightOffset = 18u;
constexpr usize kStrFrameQscaleOffset = 20u;
constexpr usize kStrFrameMagicOffset = 22u;
constexpr usize kStrFrameVersionOffset = 26u;
constexpr usize kMdecFrameHeaderBytes = 8u;
constexpr usize kBlockDim = 8u;
constexpr usize kBlockSize = 64u;
constexpr usize kMacroblockDim = 16u;
constexpr usize kRgbaStride = 4u;
constexpr u8 kAlphaOpaque = 255u;
constexpr u16 kEobToken = 0xFE00u;
constexpr u16 kEscapePrefix = 0x01u;
constexpr u32 kShortAcPrefix = 0x03u;
constexpr u32 kEscapeBits = 6u;
constexpr u32 kDcLevelBits = 10u;
constexpr u32 kBitBufWidth = 32u;
constexpr u32 kByteShift8 = 8u;
constexpr u32 kByteShift16 = 16u;
constexpr u32 kByteShift24 = 24u;
constexpr usize kByteIndex3 = 3u;
constexpr usize kLumaBlockCount = 4u;
constexpr usize kMdecQscaleOffset = 4u;
constexpr f32 kDequantDivisor = 8.0f;
constexpr f64 kIdctCosDenom = 16.0;
constexpr i32 kRgbBias = 128;
constexpr i32 kByteMax = 255;

// Standard PS1 MDEC zigzag order.
constexpr std::array<u8, kBlockSize> kZigzag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

// Standard PS1 MDEC quantization matrix (JPEG/MPEG-1 intra default).
constexpr std::array<u8, kBlockSize> kQuantTable = {
    2,  16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34,
    34, 38, 22, 22, 26, 27, 29, 34, 37, 40, 22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32,
    35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
};

[[nodiscard]] u16 ReadLe16(const u8* p, usize off) noexcept {
    return static_cast<u16>(static_cast<u16>(p[off]) | (static_cast<u16>(p[off + 1u]) << kByteShift8));
}

[[nodiscard]] u32 ReadLe32(const u8* p, usize off) noexcept {
    return static_cast<u32>(p[off]) | (static_cast<u32>(p[off + 1u]) << kByteShift8) |
           (static_cast<u32>(p[off + 2u]) << kByteShift16) | (static_cast<u32>(p[off + kByteIndex3]) << kByteShift24);
}

[[nodiscard]] u8 ClampByte(i32 v) noexcept {
    return static_cast<u8>(std::clamp(v, 0, kByteMax));
}

struct BitReader16 {
    const u8* data = nullptr;
    usize byte_size = 0u;
    usize word_pos = 0u;
    u32 bit_buf = 0u;
    u32 bits_left = 0u;

    void Fill() noexcept {
        constexpr u32 kRefillThreshold = 16u;
        while (bits_left <= kRefillThreshold && (word_pos + 1u) * 2u <= byte_size) {
            const u16 w = ReadLe16(data, word_pos * 2u);
            ++word_pos;
            bit_buf |= static_cast<u32>(w) << (kRefillThreshold - bits_left);
            bits_left += kRefillThreshold;
        }
    }

    [[nodiscard]] u32 Peek(u32 count) noexcept {
        Fill();
        return bit_buf >> (kBitBufWidth - count);
    }

    void Consume(u32 count) noexcept {
        bit_buf <<= count;
        bits_left = (bits_left >= count) ? (bits_left - count) : 0u;
    }

    [[nodiscard]] u32 ReadBits(u32 count) noexcept {
        const u32 val = Peek(count);
        Consume(count);
        return val;
    }

    [[nodiscard]] bool Empty() const noexcept { return bits_left == 0u && (word_pos + 1u) * 2u > byte_size; }
};

[[nodiscard]] i32 SignExtend10(u32 val) noexcept {
    constexpr u32 kSignBit = 0x200u;
    constexpr i32 kSignWrap = 0x400;
    return (val & kSignBit) != 0u ? (static_cast<i32>(val) - kSignWrap) : static_cast<i32>(val);
}

// Decodes one 8x8 MDEC v2 block using simplified run-level / escape decoding.
void DecodeMdecBlock(BitReader16& br, u16 qscale, std::array<f32, kBlockSize>& coeffs) noexcept {
    coeffs.fill(0.0f);
    if (br.Empty()) return;

    // 10-bit signed DC coefficient.
    const i32 dc = SignExtend10(br.ReadBits(kDcLevelBits));
    coeffs[0] = static_cast<f32>(dc * static_cast<i32>(kQuantTable[0]));

    usize k = 0u;
    constexpr usize kMaxAcLoop = 64u;
    for (usize step = 0u; step < kMaxAcLoop && !br.Empty(); ++step) {
        const u32 peek2 = br.Peek(2u);
        if (peek2 == 0x02u) { // End of block: '10'
            br.Consume(2u);
            break;
        }
        if (br.Peek(kEscapeBits) == kEscapePrefix) { // Escape: '000001' + 6-bit run + 10-bit signed level
            br.Consume(kEscapeBits);
            const u32 run = br.ReadBits(kEscapeBits);
            const i32 level = SignExtend10(br.ReadBits(kDcLevelBits));
            k += run + 1u;
            if (k >= kBlockSize) break;
            const usize zz = kZigzag[k];
            coeffs[zz] = static_cast<f32>(level * static_cast<i32>(kQuantTable[zz]) * static_cast<i32>(qscale)) /
                         kDequantDivisor;
            continue;
        }
        // Short common AC code: '11s' -> run=0, level=+/-1
        if (peek2 == kShortAcPrefix) {
            br.Consume(2u);
            const bool neg = br.ReadBits(1u) != 0u;
            ++k;
            if (k >= kBlockSize) break;
            const usize zz = kZigzag[k];
            const i32 level = neg ? -1 : 1;
            coeffs[zz] = static_cast<f32>(level * static_cast<i32>(kQuantTable[zz]) * static_cast<i32>(qscale)) /
                         kDequantDivisor;
            continue;
        }
        // Fallback: consume 1 bit to prevent infinite loop on malformed streams.
        br.Consume(1u);
    }
    (void)kEobToken;
}

const std::array<std::array<f32, kBlockDim>, kBlockDim>& IdctCosTable() noexcept {
    static const auto table = [] {
        std::array<std::array<f32, kBlockDim>, kBlockDim> tbl{};
        constexpr f64 kPi = std::numbers::pi_v<f64>;
        for (usize u = 0u; u < kBlockDim; ++u) {
            const f64 alpha = (u == 0u) ? (1.0 / std::numbers::sqrt2) : 1.0;
            for (usize x = 0u; x < kBlockDim; ++x) {
                tbl[u][x] = static_cast<f32>(
                    alpha * 0.5 *
                    std::cos(((2.0 * static_cast<f64>(x) + 1.0) * static_cast<f64>(u) * kPi) / kIdctCosDenom));
            }
        }
        return tbl;
    }();
    return table;
}

void Idct8x8(const std::array<f32, kBlockSize>& in, std::array<i32, kBlockSize>& out) noexcept {
    const auto& cos_tbl = IdctCosTable();
    std::array<f32, kBlockSize> tmp{};

    for (usize y = 0u; y < kBlockDim; ++y) {
        for (usize x = 0u; x < kBlockDim; ++x) {
            f32 sum = 0.0f;
            for (usize u = 0u; u < kBlockDim; ++u) {
                sum += in[y * kBlockDim + u] * cos_tbl[u][x];
            }
            tmp[y * kBlockDim + x] = sum;
        }
    }
    for (usize y = 0u; y < kBlockDim; ++y) {
        for (usize x = 0u; x < kBlockDim; ++x) {
            f32 sum = 0.0f;
            for (usize v = 0u; v < kBlockDim; ++v) {
                sum += tmp[v * kBlockDim + x] * cos_tbl[v][y];
            }
            out[y * kBlockDim + x] = static_cast<i32>(std::lround(sum));
        }
    }
}

void WriteMacroblockRgba(u8* rgba, u16 width, u16 height, usize mb_x, usize mb_y, const std::array<i32, kBlockSize>& cr,
                         const std::array<i32, kBlockSize>& cb,
                         const std::array<std::array<i32, kBlockSize>, kLumaBlockCount>& luma) noexcept {
    constexpr f32 kCrToR = 1.402f;
    constexpr f32 kCbToG = 0.344136f;
    constexpr f32 kCrToG = 0.714136f;
    constexpr f32 kCbToB = 1.772f;

    for (usize py = 0u; py < kMacroblockDim; ++py) {
        const usize img_y = mb_y * kMacroblockDim + py;
        if (img_y >= height) continue;
        for (usize px = 0u; px < kMacroblockDim; ++px) {
            const usize img_x = mb_x * kMacroblockDim + px;
            if (img_x >= width) continue;
            const usize sub = ((py >= kBlockDim) ? 2u : 0u) + ((px >= kBlockDim) ? 1u : 0u);
            const usize ly = py & (kBlockDim - 1u);
            const usize lx = px & (kBlockDim - 1u);
            const i32 y_val = luma[sub][ly * kBlockDim + lx] + kRgbBias;
            const i32 c_idx = static_cast<i32>((py >> 1u) * kBlockDim + (px >> 1u));
            const auto cr_v = static_cast<f32>(cr[static_cast<usize>(c_idx)]);
            const auto cb_v = static_cast<f32>(cb[static_cast<usize>(c_idx)]);

            const i32 r = static_cast<i32>(std::lround(static_cast<f32>(y_val) + kCrToR * cr_v));
            const i32 g = static_cast<i32>(std::lround(static_cast<f32>(y_val) - kCbToG * cb_v - kCrToG * cr_v));
            const i32 b = static_cast<i32>(std::lround(static_cast<f32>(y_val) + kCbToB * cb_v));
            const usize dst = (img_y * width + img_x) * kRgbaStride;
            rgba[dst] = ClampByte(r);
            rgba[dst + 1u] = ClampByte(g);
            rgba[dst + 2u] = ClampByte(b);
            rgba[dst + kByteIndex3] = kAlphaOpaque;
        }
    }
}

} // namespace

bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 qscale, std::vector<u8>& out_rgba) {
    if (width == 0u || height == 0u || bitstream.size() < kMdecFrameHeaderBytes) return false;
    out_rgba.assign(static_cast<usize>(width) * height * kRgbaStride, 0u);

    const u16 hdr_qscale = ReadLe16(bitstream.data(), kMdecQscaleOffset);
    const u16 active_q = (hdr_qscale > 0u) ? hdr_qscale : std::max<u16>(qscale, 1u);
    BitReader16 br{bitstream.data() + kMdecFrameHeaderBytes, bitstream.size() - kMdecFrameHeaderBytes, 0u, 0u, 0u};

    const usize mb_cols = (static_cast<usize>(width) + kMacroblockDim - 1u) / kMacroblockDim;
    const usize mb_rows = (static_cast<usize>(height) + kMacroblockDim - 1u) / kMacroblockDim;
    std::array<f32, kBlockSize> coeffs{};
    std::array<i32, kBlockSize> cr{};
    std::array<i32, kBlockSize> cb{};
    std::array<std::array<i32, kBlockSize>, kLumaBlockCount> luma{};

    for (usize mb_x = 0u; mb_x < mb_cols; ++mb_x) {
        for (usize mb_y = 0u; mb_y < mb_rows; ++mb_y) {
            DecodeMdecBlock(br, active_q, coeffs);
            Idct8x8(coeffs, cr);
            DecodeMdecBlock(br, active_q, coeffs);
            Idct8x8(coeffs, cb);
            for (usize b = 0u; b < kLumaBlockCount; ++b) {
                DecodeMdecBlock(br, active_q, coeffs);
                Idct8x8(coeffs, luma[b]);
            }
            WriteMacroblockRgba(out_rgba.data(), width, height, mb_x, mb_y, cr, cb, luma);
        }
    }
    return true;
}

void StrStreamPlayer::Open(SectorReadFn reader, SPUSynth* audio_sink) {
    Close();
    m_reader = std::move(reader);
    m_audio_sink = audio_sink;
    m_eof = !static_cast<bool>(m_reader);
}

void StrStreamPlayer::OpenMemoryView(ByteSpan str_bytes, SPUSynth* audio_sink) {
    const auto* raw = reinterpret_cast<const u8*>(str_bytes.data());
    const usize total = str_bytes.size();
    enum class Layout : u8 { Mode2Form2, Raw2352, Iso2048 };
    Layout layout = Layout::Mode2Form2;
    if (total >= kStrRawSectorBytes && total % kStrRawSectorBytes == 0u && HasCdSync(raw, total)) {
        layout = Layout::Raw2352;
    } else if (total >= kStrIsoSectorBytes && total % kStrIsoSectorBytes == 0u &&
               ReadLe32(raw, 0u) == kStrSectorMagic) {
        layout = Layout::Iso2048;
    }

    usize cursor = 0u;
    Open(
        [str_bytes, cursor, layout](std::span<u8, kStrSectorBytes> out) mutable -> bool {
            if (layout == Layout::Raw2352) {
                if (cursor + kStrRawSectorBytes > str_bytes.size()) return false;
                std::memcpy(out.data(), str_bytes.data() + cursor + kStrRawHeaderBytes, kStrSectorBytes);
                cursor += kStrRawSectorBytes;
                return true;
            }
            if (layout == Layout::Iso2048) {
                if (cursor + kStrIsoSectorBytes > str_bytes.size()) return false;
                std::ranges::fill(out, 0u);
                out[2] = kSubmodeVideoFlag;
                out[kSubheaderCopyOffset + 2u] = kSubmodeVideoFlag;
                std::memcpy(out.data() + kSubheaderBytes, str_bytes.data() + cursor, kStrIsoSectorBytes);
                cursor += kStrIsoSectorBytes;
                return true;
            }
            if (cursor + kStrSectorBytes > str_bytes.size()) return false;
            std::memcpy(out.data(), str_bytes.data() + cursor, kStrSectorBytes);
            cursor += kStrSectorBytes;
            return true;
        },
        audio_sink);
}

void StrStreamPlayer::Close() noexcept {
    m_reader = nullptr;
    m_audio_sink = nullptr;
    m_frame = StrVideoFrame{};
    m_frame_bitstream.clear();
    m_frames_decoded = 0u;
    m_audio_sectors_demuxed = 0u;
    m_sectors_read = 0u;
    m_eof = true;
}

bool StrStreamPlayer::ProcessVideoSector(const u8* data, FrameAssembly& state) {
    if (ReadLe32(data, 0u) != kStrSectorMagic) return false;
    const u16 chunk_idx = ReadLe16(data, kStrChunkIndexOffset);
    const u16 chunk_cnt = ReadLe16(data, kStrChunkCountOffset);
    if (chunk_cnt == 0u) return false;

    if (chunk_idx == 0u) {
        state.expected_chunk = 0u;
        state.total_chunks = chunk_cnt;
        state.frame_size = ReadLe32(data, kStrFrameSizeOffset);
        if (state.frame_size == 0u || state.frame_size > kMaxSingleFrameBytes) return false;
        if (ReadLe16(data, kStrFrameMagicOffset) != kStrFrameMagic) return false;
        m_frame.frame_number = ReadLe32(data, kStrFrameNumberOffset);
        m_frame.width = ReadLe16(data, kStrFrameWidthOffset);
        m_frame.height = ReadLe16(data, kStrFrameHeightOffset);
        m_frame.qscale = ReadLe16(data, kStrFrameQscaleOffset);
        m_frame.version = ReadLe16(data, kStrFrameVersionOffset);
        m_frame_bitstream.clear();
        m_frame_bitstream.reserve(state.frame_size);
    } else if (chunk_idx != state.expected_chunk || chunk_cnt != state.total_chunks) {
        state = FrameAssembly{};
        m_frame_bitstream.clear();
        return false;
    }

    const usize copy_len = std::min<usize>(kStrChunkPayloadBytes, state.frame_size - m_frame_bitstream.size());
    m_frame_bitstream.insert(m_frame_bitstream.end(), data + kStrVideoHeaderBytes,
                             data + kStrVideoHeaderBytes + copy_len);
    ++state.expected_chunk;
    if (state.expected_chunk != state.total_chunks) return false;

    if (DecodeMdecFrameRgba(m_frame_bitstream, m_frame.width, m_frame.height, m_frame.qscale, m_frame.rgba)) {
        ++m_frames_decoded;
        return true;
    }
    state = FrameAssembly{};
    m_frame_bitstream.clear();
    return false;
}

bool StrStreamPlayer::DecodeNextFrame() {
    if (!m_reader || m_eof) return false;

    std::array<u8, kStrSectorBytes> sector{};
    FrameAssembly state{};
    m_frame_bitstream.clear();

    while (m_reader(sector)) {
        ++m_sectors_read;
        if (ReadLe32(sector.data(), 0u) == kStrSectorMagic) {
            if (ProcessVideoSector(sector.data(), state)) return true;
            continue;
        }
        if (ReadLe32(sector.data(), 0u) != ReadLe32(sector.data(), kSubheaderCopyOffset)) continue;
        const u8 submode = sector[2];
        if ((submode & kSubmodeAudioFlag) != 0u) {
            ++m_audio_sectors_demuxed;
            if (m_audio_sink != nullptr) (void)m_audio_sink->PushXaSector(std::as_bytes(std::span<const u8>{sector}));
            continue;
        }
        if ((submode & kSubmodeVideoFlag) == 0u) continue;
        if (ProcessVideoSector(sector.data() + kSubheaderBytes, state)) return true;
    }

    m_eof = true;
    return false;
}

} // namespace bof3::media
