#include <bof3/assets/codecs/mdec.hpp>
#include <bof3/render/audio/str_stream_player.hpp>

#include <array>

namespace bof3::media {

bool DecodeMdecFrameRgba(std::span<const u8> bitstream, u16 width, u16 height, u16 /*qscale*/,
                         std::vector<u8>& out_rgba) {
    if (width == 0u || height == 0u) return false;
    out_rgba.resize(static_cast<usize>(width) * height * codecs::mdec::kRgbaChannels);
    const auto result = codecs::mdec::DecodeFrame(std::as_bytes(bitstream), width, height,
                                                  std::as_writable_bytes(std::span<u8>{out_rgba}));
    return result.has_value();
}

void StrStreamPlayer::ForwardAudioSector(void* userdata, const codecs::xa::Header& /*header*/,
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

bool StrStreamPlayer::DecodeAssembledFrame(const codecs::str::VideoFrameView& view) {
    m_frame.frame_number = view.header.frame_number;
    m_frame.width = view.header.width;
    m_frame.height = view.header.height;
    m_frame.qscale = view.header.qscale;
    m_frame.version = view.header.version;
    m_frame.rgba.resize(static_cast<usize>(view.header.width) * view.header.height * codecs::mdec::kRgbaChannels);
    const auto res = codecs::mdec::DecodeFrame(view.bitstream, view.header.width, view.header.height,
                                               std::as_writable_bytes(std::span<u8>{m_frame.rgba}));
    if (!res) return false;
    ++m_frames_decoded;
    return true;
}

bool StrStreamPlayer::DecodeNextFrame() {
    if (!IsOpen() || m_eof) return false;

    const codecs::str::AudioSectorSink audio_sink{m_audio_sink, &StrStreamPlayer::ForwardAudioSector};
    codecs::str::VideoFrameView view{};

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

} // namespace bof3::media
