#include <bof3/assets/codecs/str.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <new>

namespace bof3::assets::codecs::str {
namespace {

using core::byte;
using core::ByteSpan;
using core::MutByteSpan;
using core::u16;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kChunkIndexOffset = 4u;
constexpr usize kChunkCountOffset = 6u;
constexpr usize kFrameNumberOffset = 8u;
constexpr usize kFrameSizeOffset = 12u;
constexpr usize kFrameWidthOffset = 16u;
constexpr usize kFrameHeightOffset = 18u;
constexpr usize kFrameQscaleOffset = 20u;
constexpr usize kFrameMagicOffset = 22u;
constexpr usize kFrameVersionOffset = 26u;
constexpr usize kSubheaderCopyOffset = 4u;
constexpr usize kByteIndex3 = 3u;
constexpr usize kMagicBytes = 4u;
constexpr usize kReadAheadSectors = 256u;
constexpr u32 kByteShift8 = 8u;
constexpr u32 kByteShift16 = 16u;
constexpr u32 kByteShift24 = 24u;

constexpr std::array<byte, 12> kCdSyncPattern = {
    byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
    byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
};

[[nodiscard]] u16 ReadLe16(ByteSpan data, usize off) noexcept {
    return static_cast<u16>(static_cast<u16>(std::to_integer<u8>(data[off])) |
                            (static_cast<u16>(std::to_integer<u8>(data[off + 1u])) << kByteShift8));
}

[[nodiscard]] u32 ReadLe32(ByteSpan data, usize off) noexcept {
    return static_cast<u32>(std::to_integer<u8>(data[off])) |
           (static_cast<u32>(std::to_integer<u8>(data[off + 1u])) << kByteShift8) |
           (static_cast<u32>(std::to_integer<u8>(data[off + 2u])) << kByteShift16) |
           (static_cast<u32>(std::to_integer<u8>(data[off + kByteIndex3])) << kByteShift24);
}

[[nodiscard]] SectorFraming DetectFraming(const io::ByteSource& source) noexcept {
    const u64 total = source.size();
    std::array<byte, kRawHeaderBytes> head{};
    if (total >= kRawSectorBytes && total % kRawSectorBytes == 0u && io::ReadExact(source, 0u, head).has_value() &&
        std::memcmp(head.data(), kCdSyncPattern.data(), kCdSyncPattern.size()) == 0) {
        return SectorFraming::Raw2352;
    }
    if (total >= kIsoSectorBytes && total % kIsoSectorBytes == 0u &&
        io::ReadExact(source, 0u, std::span{head}.first(kMagicBytes)).has_value() &&
        ReadLe32(head, 0u) == kSectorMagic) {
        return SectorFraming::Iso2048;
    }
    return SectorFraming::Mode22336;
}

} // namespace

void StreamDemuxer::Reset(const io::ByteSource& source) noexcept {
    Clear();
    m_source = &source;
    m_cursor = 0u;
    m_framing = DetectFraming(source);
    m_eof = source.size() == 0u;
}

void StreamDemuxer::Clear() noexcept {
    m_source = nullptr;
    m_cursor = 0u;
    m_framing = SectorFraming::Mode22336;
    m_assembly = FrameAssembly{};
    m_read_pos = 0u;
    m_read_valid = 0u;
    m_frame_buffer.clear();
    m_sectors_read = 0u;
    m_frames_demuxed = 0u;
    m_audio_sectors_demuxed = 0u;
    m_eof = true;
}

usize StreamDemuxer::FramingStride() const noexcept {
    if (m_framing == SectorFraming::Raw2352) return kRawSectorBytes;
    if (m_framing == SectorFraming::Iso2048) return kIsoSectorBytes;
    return kSectorBytes;
}

bool StreamDemuxer::RefillReadBuffer(u64 total, usize stride) noexcept {
    if (m_cursor + stride > total) return false;
    const u64 sectors_left = (total - m_cursor) / stride;
    const auto batch_sectors = static_cast<usize>(std::min<u64>(sectors_left, kReadAheadSectors));
    const usize batch_bytes = batch_sectors * stride;
    if (m_read_cap < batch_bytes) {
        std::unique_ptr<byte[]> next(new (std::nothrow) byte[batch_bytes]);
        if (!next) return false;
        m_read_buf = std::move(next);
        m_read_cap = batch_bytes;
    }
    if (!io::ReadExact(*m_source, m_cursor, MutByteSpan{m_read_buf.get(), batch_bytes}).has_value()) {
        return false;
    }
    m_read_pos = 0u;
    m_read_valid = batch_bytes;
    return true;
}

bool StreamDemuxer::ReadNextSector(std::span<byte, kSectorBytes> out_sector) noexcept {
    if (m_source == nullptr) return false;
    const usize stride = FramingStride();
    if (m_read_pos + stride > m_read_valid) {
        if (!RefillReadBuffer(m_source->size(), stride)) return false;
    }

    const byte* src = m_read_buf.get() + m_read_pos;
    if (m_framing == SectorFraming::Raw2352) {
        std::memcpy(out_sector.data(), src + kRawHeaderBytes, kSectorBytes);
    } else if (m_framing == SectorFraming::Iso2048) {
        std::ranges::fill(out_sector, byte{0});
        out_sector[2] = static_cast<byte>(xa::kSubmodeVideoFlag);
        out_sector[kSubheaderCopyOffset + 2u] = static_cast<byte>(xa::kSubmodeVideoFlag);
        std::memcpy(out_sector.data() + xa::kSubheaderBytes, src, kIsoSectorBytes);
    } else {
        std::memcpy(out_sector.data(), src, kSectorBytes);
    }
    m_read_pos += stride;
    m_cursor += stride;
    return true;
}

bool StreamDemuxer::ProcessVideoSector(ByteSpan data, VideoFrameView& out_frame) noexcept {
    if (data.size() < kVideoHeaderBytes + kChunkPayloadBytes) return false;
    if (ReadLe32(data, 0u) != kSectorMagic) return false;

    const u16 chunk_idx = ReadLe16(data, kChunkIndexOffset);
    const u16 chunk_cnt = ReadLe16(data, kChunkCountOffset);
    if (chunk_cnt == 0u) return false;

    if (chunk_idx == 0u) {
        const u32 frame_size = ReadLe32(data, kFrameSizeOffset);
        if (frame_size == 0u || frame_size > kMaxFrameBytes) return false;
        if (ReadLe16(data, kFrameMagicOffset) != kFrameMagic) return false;

        m_assembly.header = FrameHeader{
            ReadLe32(data, kFrameNumberOffset),
            frame_size,
            ReadLe16(data, kFrameWidthOffset),
            ReadLe16(data, kFrameHeightOffset),
            ReadLe16(data, kFrameQscaleOffset),
            ReadLe16(data, kFrameVersionOffset),
            chunk_cnt,
        };
        m_assembly.expected_chunk = 0u;
        m_assembly.total_chunks = chunk_cnt;
        m_frame_buffer.clear();
        if (m_frame_buffer.capacity() < frame_size) m_frame_buffer.reserve(frame_size);
    } else if (chunk_idx != m_assembly.expected_chunk || chunk_cnt != m_assembly.total_chunks) {
        m_assembly = FrameAssembly{};
        m_frame_buffer.clear();
        return false;
    }

    const usize remaining = m_assembly.header.frame_size - m_frame_buffer.size();
    const usize copy_len = std::min<usize>(kChunkPayloadBytes, remaining);
    const ByteSpan chunk = data.subspan(kVideoHeaderBytes, copy_len);
    m_frame_buffer.insert(m_frame_buffer.end(), chunk.begin(), chunk.end());
    ++m_assembly.expected_chunk;

    if (m_assembly.expected_chunk != m_assembly.total_chunks) return false;

    ++m_frames_demuxed;
    out_frame = VideoFrameView{m_assembly.header, ByteSpan{m_frame_buffer}};
    m_assembly = FrameAssembly{};
    return true;
}

bool StreamDemuxer::FeedSector(ByteSpan sector_2336, VideoFrameView& out_frame, AudioSectorSink audio_sink) noexcept {
    if (sector_2336.size() < kSectorBytes) return false;
    ++m_sectors_read;

    if (ReadLe32(sector_2336, 0u) == kSectorMagic) {
        return ProcessVideoSector(sector_2336, out_frame);
    }

    const auto hdr = xa::ParseHeader(sector_2336);
    if (!hdr) return false;

    if (hdr->IsAudio()) {
        ++m_audio_sectors_demuxed;
        if (audio_sink.on_sector != nullptr) audio_sink.on_sector(audio_sink.userdata, *hdr, sector_2336);
        return false;
    }

    if (!hdr->IsVideo()) return false;
    return ProcessVideoSector(sector_2336.subspan(xa::kSubheaderBytes), out_frame);
}

bool StreamDemuxer::NextFrame(VideoFrameView& out_frame, AudioSectorSink audio_sink) noexcept {
    if (m_source == nullptr || m_eof) return false;

    while (ReadNextSector(m_sector_buf)) {
        if (FeedSector(m_sector_buf, out_frame, audio_sink)) return true;
    }

    m_eof = true;
    return false;
}

std::expected<bool, std::string_view> StreamDemuxer::DecodeNextFrame(FrameHeader& out_header, MutByteSpan out_rgba,
                                                                     AudioSectorSink audio_sink) noexcept {
    VideoFrameView view{};
    if (!NextFrame(view, audio_sink)) return false;
    out_header = view.header;
    const auto decoded = mdec::DecodeFrame(view.bitstream, view.header.width, view.header.height, out_rgba);
    if (!decoded) return std::unexpected(decoded.error());
    return true;
}

} // namespace bof3::assets::codecs::str
