#pragma once

#include <bof3/assets/codecs/str.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/io/source.hpp>
#include <engine/core/scalars.hpp>

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace bof3::media {

using ::core::ByteSpan;
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kStrSectorBytes = codecs::str::kSectorBytes;
inline constexpr usize kStrRawSectorBytes = codecs::str::kRawSectorBytes;
inline constexpr usize kStrRawHeaderBytes = codecs::str::kRawHeaderBytes;
inline constexpr usize kStrIsoSectorBytes = codecs::str::kIsoSectorBytes;
inline constexpr usize kStrChunkPayloadBytes = codecs::str::kChunkPayloadBytes;
inline constexpr usize kStrVideoHeaderBytes = codecs::str::kVideoHeaderBytes;
inline constexpr u32 kStrSectorMagic = codecs::str::kSectorMagic;
inline constexpr u16 kStrFrameMagic = codecs::str::kFrameMagic;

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

// Decodes a single PS1 MDEC v2/v3 frame bitstream into RGBA8 pixels using bof3::codecs::mdec.
[[nodiscard]] bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 qscale,
                                       std::vector<u8>& out_rgba);

// Streaming STR MDEC+XA player backed by bof3::codecs::str::StreamDemuxer and bof3::codecs::mdec:
// reads sectors incrementally from an io::ByteSource (VFS), a ByteSpan memory view, or a custom
// SectorReadFn without loading the whole movie into RAM, demuxes interleaved XA audio sectors
// directly into an optional SPUSynth sink, and decodes one MDEC video frame at a time.
class StrStreamPlayer {
public:
    StrStreamPlayer() = default;

    // Opens a stream directly from an io::ByteSource (e.g., opened from io::Vfs).
    // The ByteSource must outlive the active playback session.
    void OpenSource(const io::ByteSource& source, SPUSynth* audio_sink = nullptr);

    // Opens a stream from an incremental sector reader callback.
    void Open(SectorReadFn reader, SPUSynth* audio_sink = nullptr);

    // Convenience helper for opening from an existing contiguous memory span without copying it.
    void OpenMemoryView(ByteSpan str_bytes, SPUSynth* audio_sink = nullptr);

    void Close() noexcept;
    [[nodiscard]] bool IsOpen() const noexcept { return m_demuxer.IsOpen() || static_cast<bool>(m_reader); }
    [[nodiscard]] bool HasEnded() const noexcept { return m_eof; }

    // Advances sector-by-sector until the next complete video frame is decoded.
    // Interleaved XA audio sectors encountered along the way are forwarded to `audio_sink`.
    [[nodiscard]] bool DecodeNextFrame();

    [[nodiscard]] const StrVideoFrame& CurrentFrame() const noexcept { return m_frame; }
    [[nodiscard]] u32 DecodedFrameCount() const noexcept { return m_frames_decoded; }
    [[nodiscard]] u32 DemuxedAudioSectors() const noexcept { return m_demuxer.AudioSectorsDemuxed(); }
    [[nodiscard]] u32 SectorsRead() const noexcept { return m_demuxer.SectorsRead(); }
    [[nodiscard]] usize PeakBitstreamBytes() const noexcept { return m_demuxer.PeakBitstreamBytes(); }

private:
    static void ForwardAudioSector(void* userdata, const codecs::xa::Header& header, ByteSpan sector_2336) noexcept;
    [[nodiscard]] bool DecodeAssembledFrame(const codecs::str::VideoFrameView& view);

    codecs::str::StreamDemuxer m_demuxer;
    std::optional<io::MemorySource> m_memory_source;
    SectorReadFn m_reader;
    SPUSynth* m_audio_sink = nullptr;
    StrVideoFrame m_frame{};
    u32 m_frames_decoded = 0u;
    bool m_eof = true;
};

} // namespace bof3::media
