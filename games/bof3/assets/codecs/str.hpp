#pragma once

#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/assets/codecs/xa.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/source.hpp>

#include <array>
#include <expected>
#include <memory>
#include <string_view>
#include <vector>

namespace bof3::assets::codecs::str {

inline constexpr ::core::usize kSectorBytes = xa::kSectorBytes;
inline constexpr ::core::usize kRawSectorBytes = 2352u;
inline constexpr ::core::usize kRawHeaderBytes = 16u;
inline constexpr ::core::usize kIsoSectorBytes = 2048u;
inline constexpr ::core::usize kVideoHeaderBytes = 32u;
inline constexpr ::core::usize kChunkPayloadBytes = 2016u;
inline constexpr ::core::u32 kSectorMagic = 0x80010160u;
inline constexpr ::core::u16 kFrameMagic = 0x3800u;
inline constexpr ::core::usize kMaxFrameBytes = 256u * 1024u;

enum class SectorFraming : ::core::u8 {
    Mode22336,
    Raw2352,
    Iso2048,
};

struct FrameHeader {
    ::core::u32 frame_number = 0u;
    ::core::u32 frame_size = 0u;
    ::core::u16 width = 0u;
    ::core::u16 height = 0u;
    ::core::u16 qscale = 0u;
    ::core::u16 version = 0u;
    ::core::u16 chunk_count = 0u;
};

struct VideoFrameView {
    FrameHeader header{};
    ::core::ByteSpan bitstream;
};

// Non-owning zero-allocation sink for interleaved XA audio sectors demuxed from an STR stream.
struct AudioSectorSink {
    void* userdata = nullptr;
    void (*on_sector)(void* userdata, const xa::Header& header, ::core::ByteSpan sector_2336) noexcept = nullptr;
};

// Incremental STR/XA demuxer pulling directly from an io::ByteSource without file paths or
// whole-stream buffering. Auto-detects 2352, 2336, and 2048 byte sector framing and reuses a
// single bounded frame assembly buffer (zero steady-state allocations).
class StreamDemuxer {
public:
    StreamDemuxer() = default;

    // Binds the demuxer to a ByteSource (must outlive the demuxer) and probes sector framing.
    void Reset(const io::ByteSource& source) noexcept;
    void Clear() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_source != nullptr; }
    [[nodiscard]] bool HasEnded() const noexcept { return m_eof; }
    [[nodiscard]] SectorFraming Framing() const noexcept { return m_framing; }
    [[nodiscard]] ::core::u32 SectorsRead() const noexcept { return m_sectors_read; }
    [[nodiscard]] ::core::u32 FramesDemuxed() const noexcept { return m_frames_demuxed; }
    [[nodiscard]] ::core::u32 AudioSectorsDemuxed() const noexcept { return m_audio_sectors_demuxed; }
    [[nodiscard]] ::core::usize PeakBitstreamBytes() const noexcept { return m_frame_cap; }

    // Advances sector-by-sector until the next complete video frame bitstream is assembled.
    // Interleaved XA audio sectors encountered along the way are delivered to audio_sink.
    // Returns false at EOF.
    [[nodiscard]] bool NextFrame(VideoFrameView& out_frame, AudioSectorSink audio_sink = {}) noexcept;

    // Convenience overload accepting any invocable `(const xa::Header&, ::core::ByteSpan)`.
    template <class Fn> [[nodiscard]] bool NextFrame(VideoFrameView& out_frame, Fn&& on_audio) noexcept {
        auto thunk = [](void* ctx, const xa::Header& hdr, ::core::ByteSpan sec) noexcept {
            (*static_cast<std::remove_reference_t<Fn>*>(ctx))(hdr, sec);
        };
        return NextFrame(out_frame, AudioSectorSink{&on_audio, thunk});
    }

    // Pulls the next complete video frame and decodes it directly into caller-owned out_rgba.
    [[nodiscard]] std::expected<bool, std::string_view>
    DecodeNextFrame(FrameHeader& out_header, ::core::MutByteSpan out_rgba, AudioSectorSink audio_sink = {}) noexcept;

    // Feeds one canonical 2336-byte Mode-2 sector (for callers using custom sector providers).
    // Returns true when a complete video frame is ready in out_frame.
    [[nodiscard]] bool FeedSector(::core::ByteSpan sector_2336, VideoFrameView& out_frame,
                                  AudioSectorSink audio_sink = {}) noexcept;

private:
    struct FrameAssembly {
        FrameHeader header{};
        ::core::u16 expected_chunk = 0u;
        ::core::u16 total_chunks = 0u;
    };

    [[nodiscard]] ::core::usize FramingStride() const noexcept;
    [[nodiscard]] bool RefillReadBuffer(::core::u64 total, ::core::usize stride) noexcept;
    [[nodiscard]] bool ReadNextSector(std::span<::core::byte, kSectorBytes> out_sector) noexcept;
    [[nodiscard]] bool ProcessVideoSector(::core::ByteSpan data, VideoFrameView& out_frame) noexcept;

    const io::ByteSource* m_source = nullptr;
    ::core::u64 m_cursor = 0u;
    SectorFraming m_framing = SectorFraming::Mode22336;
    FrameAssembly m_assembly{};
    std::array<::core::byte, kSectorBytes> m_sector_buf{};
    std::unique_ptr<::core::byte[]> m_read_buf;
    ::core::usize m_read_cap = 0u;
    ::core::usize m_read_pos = 0u;
    ::core::usize m_read_valid = 0u;
    std::unique_ptr<::core::byte[]> m_frame_buf;
    ::core::usize m_frame_cap = 0u;
    ::core::usize m_frame_size = 0u;
    ::core::u32 m_sectors_read = 0u;
    ::core::u32 m_frames_demuxed = 0u;
    ::core::u32 m_audio_sectors_demuxed = 0u;
    bool m_eof = true;
};

} // namespace bof3::assets::codecs::str
