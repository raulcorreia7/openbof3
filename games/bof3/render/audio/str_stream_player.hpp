#pragma once

// [bof3:str-movie] Source: PS1 STR MDEC+XA streaming player and core::IMovieSource adapter.

#include <bof3/assets/codecs/str.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/io/source.hpp>
#include <engine/core/scalars.hpp>

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace bof3::audio {

using ::core::ByteSpan;
using ::core::i16;
using ::core::i32;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kStrSectorBytes = assets::codecs::str::kSectorBytes;
inline constexpr usize kStrRawSectorBytes = assets::codecs::str::kRawSectorBytes;
inline constexpr usize kStrRawHeaderBytes = assets::codecs::str::kRawHeaderBytes;
inline constexpr usize kStrIsoSectorBytes = assets::codecs::str::kIsoSectorBytes;
inline constexpr usize kStrChunkPayloadBytes = assets::codecs::str::kChunkPayloadBytes;
inline constexpr usize kStrVideoHeaderBytes = assets::codecs::str::kVideoHeaderBytes;
inline constexpr u32 kStrSectorMagic = assets::codecs::str::kSectorMagic;
inline constexpr u16 kStrFrameMagic = assets::codecs::str::kFrameMagic;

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

// Decodes a single PS1 MDEC v2/v3 frame bitstream into RGBA8 pixels using bof3::assets::codecs::mdec.
[[nodiscard]] bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 qscale,
                                       std::vector<u8>& out_rgba);

// Streaming STR MDEC+XA player backed by bof3::assets::codecs::str::StreamDemuxer and bof3::assets::codecs::mdec:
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
    static void ForwardAudioSector(void* userdata, const assets::codecs::xa::Header& header,
                                   ByteSpan sector_2336) noexcept;
    [[nodiscard]] bool DecodeAssembledFrame(const assets::codecs::str::VideoFrameView& view);

    assets::codecs::str::StreamDemuxer m_demuxer;
    std::optional<io::MemorySource> m_memory_source;
    SectorReadFn m_reader;
    SPUSynth* m_audio_sink = nullptr;
    StrVideoFrame m_frame{};
    u32 m_frames_decoded = 0u;
    bool m_eof = true;
};

// Engine core::IMovieSource implementation backed by StrStreamPlayer (MDEC video + XA audio).
class STRMovie final : public ::core::IMovieSource {
public:
    static constexpr f64 kDefaultStrFramerate = 15.0;

    explicit STRMovie(std::vector<byte> owned_bytes, SPUSynth* audio_sink = nullptr,
                      f64 framerate = kDefaultStrFramerate);
    explicit STRMovie(const io::ByteSource& source, SPUSynth* audio_sink = nullptr,
                      f64 framerate = kDefaultStrFramerate);
    explicit STRMovie(SectorReadFn reader, SPUSynth* audio_sink = nullptr, f64 framerate = kDefaultStrFramerate);

    [[nodiscard]] ::core::MovieCodec Codec() const noexcept override { return ::core::MovieCodec::AdapterStream; }
    [[nodiscard]] u32 Width() const noexcept override { return m_player.CurrentFrame().width; }
    [[nodiscard]] u32 Height() const noexcept override { return m_player.CurrentFrame().height; }
    [[nodiscard]] f64 Framerate() const noexcept override { return m_framerate; }
    [[nodiscard]] u32 AudioSampleRate() const noexcept override { return assets::codecs::xa::kFullSampleRateHz; }
    [[nodiscard]] u32 AudioChannels() const noexcept override { return 2u; }
    [[nodiscard]] bool HasEnded() const noexcept override { return m_player.HasEnded(); }
    [[nodiscard]] bool DecodeNextFrameRgba(std::vector<byte>& out_rgba) override;

    [[nodiscard]] const StrStreamPlayer& Player() const noexcept { return m_player; }

private:
    std::vector<byte> m_owned_bytes;
    StrStreamPlayer m_player;
    f64 m_framerate = kDefaultStrFramerate;
};

} // namespace bof3::audio
