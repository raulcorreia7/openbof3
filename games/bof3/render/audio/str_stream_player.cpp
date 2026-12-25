// [bof3:str-movie] Source: PS1 STR MDEC+XA streaming player and core::IMovieSource implementation.
#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/render/audio/str_stream_player.hpp>

#include <array>
#include <cstring>

namespace bof3::audio {

bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 /*qscale*/,
                         std::vector<u8>& out_rgba) {
    if (width == 0u || height == 0u) return false;
    out_rgba.resize(static_cast<usize>(width) * height * assets::codecs::mdec::kRgbaChannels);
    const auto result = assets::codecs::mdec::DecodeFrame(std::as_bytes(bitstream), width, height,
                                                          std::as_writable_bytes(std::span<u8>{out_rgba}));
    return result.has_value();
}

void StrStreamPlayer::ForwardAudioSector(void* userdata, const assets::codecs::xa::Header& /*header*/,
                                         ByteSpan sector_2336) noexcept {
    auto* sink = static_cast<SPUSynth*>(userdata);
    if (sink != nullptr) (void)sink->PushXaSector(sector_2336);
}

void StrStreamPlayer::OpenSource(const io::ByteSource& source, SPUSynth* audio_sink) {
    Close();
    m_audio_sink = audio_sink;
    m_demuxer.Reset(source);
    m_eof = m_demuxer.HasEnded();
}

void StrStreamPlayer::Open(SectorReadFn reader, SPUSynth* audio_sink) {
    Close();
    m_reader = std::move(reader);
    m_audio_sink = audio_sink;
    m_eof = !static_cast<bool>(m_reader);
}

void StrStreamPlayer::OpenMemoryView(ByteSpan str_bytes, SPUSynth* audio_sink) {
    Close();
    m_memory_source.emplace(str_bytes);
    m_audio_sink = audio_sink;
    m_demuxer.Reset(*m_memory_source);
    m_eof = m_demuxer.HasEnded();
}

void StrStreamPlayer::Close() noexcept {
    m_demuxer.Clear();
    m_memory_source.reset();
    m_reader = nullptr;
    m_audio_sink = nullptr;
    m_frame = StrVideoFrame{};
    m_frames_decoded = 0u;
    m_eof = true;
}

bool StrStreamPlayer::DecodeAssembledFrame(const assets::codecs::str::VideoFrameView& view) {
    m_frame.frame_number = view.header.frame_number;
    m_frame.width = view.header.width;
    m_frame.height = view.header.height;
    m_frame.qscale = view.header.qscale;
    m_frame.version = view.header.version;
    m_frame.rgba.resize(static_cast<usize>(view.header.width) * view.header.height *
                        assets::codecs::mdec::kRgbaChannels);
    const auto res = assets::codecs::mdec::DecodeFrame(view.bitstream, view.header.width, view.header.height,
                                                       std::as_writable_bytes(std::span<u8>{m_frame.rgba}));
    if (!res) return false;
    ++m_frames_decoded;
    return true;
}

bool StrStreamPlayer::DecodeNextFrame() {
    if (!IsOpen() || m_eof) return false;

    const assets::codecs::str::AudioSectorSink audio_sink{m_audio_sink, &StrStreamPlayer::ForwardAudioSector};
    assets::codecs::str::VideoFrameView view{};

    if (m_demuxer.IsOpen()) {
        while (m_demuxer.NextFrame(view, audio_sink)) {
            if (DecodeAssembledFrame(view)) return true;
        }
        m_eof = true;
        return false;
    }

    std::array<u8, kStrSectorBytes> sector{};
    while (m_reader(sector)) {
        if (m_demuxer.FeedSector(std::as_bytes(std::span<const u8, kStrSectorBytes>{sector}), view, audio_sink)) {
            if (DecodeAssembledFrame(view)) return true;
        }
    }
    m_eof = true;
    return false;
}

STRMovie::STRMovie(std::vector<byte> owned_bytes, SPUSynth* audio_sink, f64 framerate)
    : m_owned_bytes(std::move(owned_bytes)), m_framerate(framerate) {
    m_player.OpenMemoryView(m_owned_bytes, audio_sink);
}

STRMovie::STRMovie(const io::ByteSource& source, SPUSynth* audio_sink, f64 framerate) : m_framerate(framerate) {
    m_player.OpenSource(source, audio_sink);
}

STRMovie::STRMovie(SectorReadFn reader, SPUSynth* audio_sink, f64 framerate) : m_framerate(framerate) {
    m_player.Open(std::move(reader), audio_sink);
}

bool STRMovie::DecodeNextFrameRgba(std::vector<byte>& out_rgba) {
    if (!m_player.DecodeNextFrame()) return false;
    const auto& rgba = m_player.CurrentFrame().rgba;
    out_rgba.resize(rgba.size());
    if (!rgba.empty()) std::memcpy(out_rgba.data(), rgba.data(), rgba.size());
    return true;
}

} // namespace bof3::audio
