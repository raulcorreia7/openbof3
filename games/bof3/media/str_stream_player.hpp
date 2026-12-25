#pragma once

#include <bof3/media/spu_synth.hpp>
#include <engine/core/scalars.hpp>

#include <functional>
#include <span>
#include <vector>

namespace bof3::media {

using core::ByteSpan;
using core::i16;
using core::i32;
using core::u16;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kStrSectorBytes = 2336u;
inline constexpr usize kStrRawSectorBytes = 2352u;
inline constexpr usize kStrRawHeaderBytes = 16u;
inline constexpr usize kStrIsoSectorBytes = 2048u;
inline constexpr usize kStrChunkPayloadBytes = 2016u;
inline constexpr usize kStrVideoHeaderBytes = 32u;
inline constexpr u32 kStrSectorMagic = 0x80010160u;
inline constexpr u16 kStrFrameMagic = 0x3800u;

struct StrVideoFrame {
    u32 frame_number = 0u;
    u16 width = 0u;
    u16 height = 0u;
    u16 qscale = 0u;
    u16 version = 0u;
    std::vector<u8> rgba; // width * height * 4 bytes
};

// Reads the next 2336-byte Mode 2 Form 2 CD-ROM sector into `out_sector`.
// Returns false on EOF or read error.
using SectorReadFn = std::function<bool(std::span<u8, kStrSectorBytes> out_sector)>;

// Decodes a single PS1 MDEC v2/v3 frame bitstream into RGBA8 pixels.
[[nodiscard]] bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 qscale,
                                       std::vector<u8>& out_rgba);

// Streaming STR MDEC+XA player: reads sectors incrementally one at a time without
// loading the whole movie into RAM, demuxes interleaved XA audio sectors directly
// into an optional SPUSynth sink (or internal audio counter), and decodes one
// MDEC video frame at a time into a reusable RGBA8 buffer.
class StrStreamPlayer {
public:
    StrStreamPlayer() = default;

    // Opens a stream from an incremental sector reader callback.
    void Open(SectorReadFn reader, SPUSynth* audio_sink = nullptr);

    // Convenience helper for opening from an existing contiguous memory span without copying it.
    void OpenMemoryView(ByteSpan str_bytes, SPUSynth* audio_sink = nullptr);

    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return static_cast<bool>(m_reader); }
    [[nodiscard]] bool HasEnded() const noexcept { return m_eof; }

    // Advances sector-by-sector until the next complete video frame is decoded.
    // Interleaved XA audio sectors encountered along the way are forwarded to `audio_sink`.
    [[nodiscard]] bool DecodeNextFrame();

    [[nodiscard]] const StrVideoFrame& CurrentFrame() const noexcept { return m_frame; }
    [[nodiscard]] u32 DecodedFrameCount() const noexcept { return m_frames_decoded; }
    [[nodiscard]] u32 DemuxedAudioSectors() const noexcept { return m_audio_sectors_demuxed; }
    [[nodiscard]] u32 SectorsRead() const noexcept { return m_sectors_read; }
    [[nodiscard]] usize PeakBitstreamBytes() const noexcept { return m_frame_bitstream.capacity(); }

private:
    static constexpr usize kMaxSingleFrameBytes = 256u * 1024u;

    struct FrameAssembly {
        u16 expected_chunk = 0u;
        u16 total_chunks = 0u;
        u32 frame_size = 0u;
    };

    [[nodiscard]] bool ProcessVideoSector(const u8* data, FrameAssembly& state);

    SectorReadFn m_reader;
    SPUSynth* m_audio_sink = nullptr;
    StrVideoFrame m_frame{};
    std::vector<u8> m_frame_bitstream;
    u32 m_frames_decoded = 0u;
    u32 m_audio_sectors_demuxed = 0u;
    u32 m_sectors_read = 0u;
    bool m_eof = true;
};

} // namespace bof3::media
