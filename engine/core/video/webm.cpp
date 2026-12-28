#include <engine/core/format_adapters.hpp>
#include <engine/core/raii/unique_resource.hpp>

#include "../format/codecs.hpp"
#include "webm_internal.hpp"

#include <algorithm>
#include <cstring>
#include <dav1d/dav1d.h>
#include <memory>
#include <opus/opus.h>
#include <utility>
#include <vector>

namespace core::internal {

namespace {

constexpr i32 kMaxColorByte = 255;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kRgbaAlphaOffset = 3u;
constexpr int kMaxOpusFrameSamples = 5760; // 120ms @ 48 kHz

inline u8 ClampU8(i32 v) noexcept {
    return static_cast<u8>(std::clamp(v, 0, kMaxColorByte));
}

void Dav1dPictureToRgba(const Dav1dPicture& pic, std::vector<byte>& out_rgba) {
    const auto w = static_cast<usize>(pic.p.w);
    const auto h = static_cast<usize>(pic.p.h);
    out_rgba.resize(w * h * kRgbaBytesPerPixel);

    const bool high_bit_depth = pic.p.bpc > 8;
    const int shift = high_bit_depth ? (pic.p.bpc - 8) : 0;
    const bool sub_x = (pic.p.layout == DAV1D_PIXEL_LAYOUT_I420 || pic.p.layout == DAV1D_PIXEL_LAYOUT_I422);
    const bool sub_y = (pic.p.layout == DAV1D_PIXEL_LAYOUT_I420);
    const bool mono = (pic.p.layout == DAV1D_PIXEL_LAYOUT_I400);

    const auto* y_plane = static_cast<const u8*>(pic.data[0]);
    const auto* u_plane = static_cast<const u8*>(pic.data[1]);
    const auto* v_plane = static_cast<const u8*>(pic.data[2]);
    const isize y_stride = pic.stride[0];
    const isize uv_stride = pic.stride[1];

    auto sample_plane = [&](const u8* base, isize stride, usize x, usize y) -> i32 {
        if (!high_bit_depth) {
            return static_cast<i32>(base[static_cast<isize>(y) * stride + static_cast<isize>(x)]);
        }
        const auto* row = reinterpret_cast<const u16*>(base + static_cast<isize>(y) * stride);
        return static_cast<i32>(row[x] >> shift);
    };

    for (usize row = 0; row < h; ++row) {
        const usize cy = sub_y ? (row >> 1u) : row;
        for (usize x = 0; x < w; ++x) {
            const usize cx = sub_x ? (x >> 1u) : x;
            const i32 y = sample_plane(y_plane, y_stride, x, row) - 16;
            const i32 u = mono ? 0 : (sample_plane(u_plane, uv_stride, cx, cy) - 128);
            const i32 v = mono ? 0 : (sample_plane(v_plane, uv_stride, cx, cy) - 128);

            // BT.709 integer approximation
            const i32 c = 298 * y;
            const i32 r = (c + 459 * v + 128) >> 8;
            const i32 g = (c - 55 * u - 136 * v + 128) >> 8;
            const i32 b = (c + 541 * u + 128) >> 8;

            const usize dst = (row * w + x) * kRgbaBytesPerPixel;
            out_rgba[dst + 0u] = static_cast<byte>(ClampU8(r));
            out_rgba[dst + 1u] = static_cast<byte>(ClampU8(g));
            out_rgba[dst + 2u] = static_cast<byte>(ClampU8(b));
            out_rgba[dst + kRgbaAlphaOffset] = byte{static_cast<u8>(kMaxColorByte)};
        }
    }
}

class WebmAv1MovieSource final : public core::IMovieSource {
public:
    WebmAv1MovieSource(std::shared_ptr<const io::ByteSource> source, WebmStreamInfo info, Dav1dContext* dav1d,
                       OpusDecoder* opus) noexcept
        : m_source(std::move(source)), m_info(info), m_video_cursor(m_source, info.first_cluster_pos, info.segment_end),
          m_audio_cursor(m_source, info.first_cluster_pos, info.segment_end), m_dav1d(dav1d), m_opus(opus) {}

    ~WebmAv1MovieSource() override {
        if (m_dav1d != nullptr) {
            dav1d_close(&m_dav1d);
        }
        if (m_opus != nullptr) {
            opus_decoder_destroy(m_opus);
            m_opus = nullptr;
        }
    }

    [[nodiscard]] core::MovieCodec Codec() const noexcept override { return core::MovieCodec::Av1Webm; }
    [[nodiscard]] u32 Width() const noexcept override { return m_info.width; }
    [[nodiscard]] u32 Height() const noexcept override { return m_info.height; }
    [[nodiscard]] f64 Framerate() const noexcept override { return m_info.framerate; }
    [[nodiscard]] u32 AudioSampleRate() const noexcept override { return m_info.has_opus ? kOpusSampleRateHz : 0u; }
    [[nodiscard]] u32 AudioChannels() const noexcept override { return m_info.has_opus ? m_info.audio_channels : 0u; }
    [[nodiscard]] bool HasEnded() const noexcept override { return m_video_ended; }

    [[nodiscard]] bool DecodeNextFrameRgba(std::vector<byte>& out_rgba) override {
        if (m_dav1d == nullptr || m_video_ended) return false;
        while (true) {
            Dav1dPicture pic{};
            const int got = dav1d_get_picture(m_dav1d, &pic);
            if (got == 0) {
                m_info.width = static_cast<u32>(pic.p.w);
                m_info.height = static_cast<u32>(pic.p.h);
                Dav1dPictureToRgba(pic, out_rgba);
                dav1d_picture_unref(&pic);
                return true;
            }
            if (got != DAV1D_ERR(EAGAIN)) {
                m_video_ended = true;
                return false;
            }
            if (!FeedNextVideoPacket()) {
                m_video_ended = true;
                return false;
            }
        }
    }

    [[nodiscard]] bool DecodeNextAudioPcm(std::vector<f32>& out_interleaved) override {
        out_interleaved.clear();
        if (m_opus == nullptr || !m_source) return false;
        WebmPacketSpan pkt{};
        if (!m_audio_cursor.NextPacket(m_info.audio_track, pkt)) return false;
        if (pkt.size == 0u || pkt.size > kMaxWebmAudioPacketBytes) return false;
        m_audio_pkt_buf.resize(pkt.size);
        if (!io::ReadExact(*m_source, pkt.offset, MutByteSpan{m_audio_pkt_buf})) {
            return false;
        }
        out_interleaved.resize(static_cast<usize>(kMaxOpusFrameSamples) * m_info.audio_channels);
        const int decoded = opus_decode_float(m_opus, reinterpret_cast<const unsigned char*>(m_audio_pkt_buf.data()),
                                              static_cast<opus_int32>(m_audio_pkt_buf.size()), out_interleaved.data(),
                                              kMaxOpusFrameSamples, 0);
        if (decoded < 0) {
            out_interleaved.clear();
            return false;
        }
        out_interleaved.resize(static_cast<usize>(decoded) * m_info.audio_channels);
        return true;
    }

private:
    [[nodiscard]] bool FeedNextVideoPacket() {
        WebmPacketSpan pkt{};
        if (!m_video_cursor.NextPacket(m_info.video_track, pkt)) return false;
        if (pkt.size == 0u || pkt.size > kMaxWebmVideoPacketBytes) return false;

        Dav1dData ddata{};
        u8* dst = dav1d_data_create(&ddata, pkt.size);
        if (dst == nullptr) return false;
        if (!io::ReadExact(*m_source, pkt.offset, MutByteSpan{reinterpret_cast<byte*>(dst), pkt.size})) {
            dav1d_data_unref(&ddata);
            return false;
        }

        int rc = 0;
        do {
            rc = dav1d_send_data(m_dav1d, &ddata);
        } while (rc == DAV1D_ERR(EAGAIN));
        if (rc < 0) {
            dav1d_data_unref(&ddata);
            return false;
        }
        return true;
    }

    std::shared_ptr<const io::ByteSource> m_source;
    WebmStreamInfo m_info;
    WebmTrackCursor m_video_cursor;
    WebmTrackCursor m_audio_cursor;
    std::vector<byte> m_audio_pkt_buf;
    Dav1dContext* m_dav1d = nullptr;
    OpusDecoder* m_opus = nullptr;
    bool m_video_ended = false;
};

} // namespace

} // namespace core::internal

namespace core::detail {

Expected<AssetPayload, AssetError> DecodeWebmContainer(ByteSpan raw) {
    io::MemorySource mem_source(raw);
    const std::shared_ptr<const io::ByteSource> non_owning(&mem_source, [](const io::ByteSource*) noexcept {});
    internal::WebmStreamInfo info{};
    if (!internal::ParseWebmStreamHeader(non_owning, info)) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    AssetPayload out{};
    out.format = kFormatWebm;
    out.bytes.assign(raw.begin(), raw.end());
    return out;
}

Expected<std::unique_ptr<core::IMovieSource>, AssetError> OpenWebmImpl(std::shared_ptr<const io::ByteSource> source) {
    internal::WebmStreamInfo info{};
    if (!internal::ParseWebmStreamHeader(source, info)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    Dav1dSettings settings{};
    dav1d_default_settings(&settings);
    settings.n_threads = 2;
    Dav1dContext* raw_dav1d = nullptr;
    if (dav1d_open(&raw_dav1d, &settings) < 0 || raw_dav1d == nullptr) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    auto dav1d = core::raii::MakeUniqueResource(raw_dav1d, [](Dav1dContext* c) noexcept {
        if (c != nullptr) dav1d_close(&c);
    });

    OpusDecoder* raw_opus = nullptr;
    if (info.has_opus) {
        int err = OPUS_OK;
        raw_opus = opus_decoder_create(static_cast<opus_int32>(internal::kOpusSampleRateHz),
                                       static_cast<int>(info.audio_channels), &err);
        if (err != OPUS_OK || raw_opus == nullptr) {
            return std::unexpected(AssetError::DecodeFailed);
        }
    }
    auto opus = core::raii::MakeUniqueResourceChecked(raw_opus, static_cast<OpusDecoder*>(nullptr),
                                                      [](OpusDecoder* o) noexcept { opus_decoder_destroy(o); });

    return std::make_unique<internal::WebmAv1MovieSource>(std::move(source), info, dav1d.Release(), opus.Release());
}

} // namespace core::detail

namespace core {

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(std::shared_ptr<const io::ByteSource> source) {
    return core::detail::OpenWebmImpl(std::move(source));
}

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(ByteSpan bytes) {
    auto owned = std::make_shared<io::MemorySource>(std::vector<byte>(bytes.begin(), bytes.end()));
    return core::detail::OpenWebmImpl(std::move(owned));
}

Expected<std::unique_ptr<IMovieSource>, AssetError> OpenMovie(std::vector<byte> owned_bytes) {
    auto owned = std::make_shared<io::MemorySource>(std::move(owned_bytes));
    return core::detail::OpenWebmImpl(std::move(owned));
}

} // namespace core
