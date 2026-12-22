#include <engine/base/format_adapters.hpp>

#include "codecs.hpp"
#include "webm_internal.hpp"

#include <algorithm>
#include <cstring>
#include <dav1d/dav1d.h>
#include <memory>
#include <opus/opus.h>
#include <utility>
#include <vector>

namespace core::detail {

namespace {

inline u8 clamp_u8(i32 v) noexcept {
    return static_cast<u8>(std::clamp(v, 0, 255));
}

void dav1d_picture_to_rgba(const Dav1dPicture& pic, std::vector<byte>& out_rgba) {
    const auto w = static_cast<usize>(pic.p.w);
    const auto h = static_cast<usize>(pic.p.h);
    out_rgba.resize(w * h * 4u);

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

    for (usize y = 0; y < h; ++y) {
        const usize cy = sub_y ? (y >> 1u) : y;
        for (usize x = 0; x < w; ++x) {
            const usize cx = sub_x ? (x >> 1u) : x;
            const i32 Y = sample_plane(y_plane, y_stride, x, y) - 16;
            const i32 U = mono ? 0 : (sample_plane(u_plane, uv_stride, cx, cy) - 128);
            const i32 V = mono ? 0 : (sample_plane(v_plane, uv_stride, cx, cy) - 128);

            // BT.709 integer approximation
            const i32 c = 298 * Y;
            const i32 r = (c + 459 * V + 128) >> 8;
            const i32 g = (c - 55 * U - 136 * V + 128) >> 8;
            const i32 b = (c + 541 * U + 128) >> 8;

            const usize dst = (y * w + x) * 4u;
            out_rgba[dst + 0u] = static_cast<byte>(clamp_u8(r));
            out_rgba[dst + 1u] = static_cast<byte>(clamp_u8(g));
            out_rgba[dst + 2u] = static_cast<byte>(clamp_u8(b));
            out_rgba[dst + 3u] = byte{255};
        }
    }
}

class WebmAv1MovieSource final : public media::IMovieSource {
public:
    WebmAv1MovieSource(std::vector<byte> raw_bytes, WebmParsed parsed, Dav1dContext* dav1d, OpusDecoder* opus) noexcept
        : bytes_(std::move(raw_bytes)), parsed_(std::move(parsed)), dav1d_(dav1d), opus_(opus) {}

    ~WebmAv1MovieSource() override {
        if (dav1d_ != nullptr) {
            dav1d_close(&dav1d_);
        }
        if (opus_ != nullptr) {
            opus_decoder_destroy(opus_);
            opus_ = nullptr;
        }
    }

    [[nodiscard]] media::MovieCodec codec() const noexcept override { return media::MovieCodec::Av1Webm; }
    [[nodiscard]] u32 width() const noexcept override { return parsed_.width; }
    [[nodiscard]] u32 height() const noexcept override { return parsed_.height; }
    [[nodiscard]] f64 framerate() const noexcept override { return parsed_.framerate; }
    [[nodiscard]] u32 audio_sample_rate() const noexcept override { return parsed_.has_opus ? 48000u : 0u; }
    [[nodiscard]] u32 audio_channels() const noexcept override {
        return parsed_.has_opus ? parsed_.audio_channels : 0u;
    }
    [[nodiscard]] bool has_ended() const noexcept override { return video_ended_; }

    [[nodiscard]] bool decode_next_frame_rgba(std::vector<byte>& out_rgba) override {
        if (dav1d_ == nullptr || video_ended_) return false;
        while (true) {
            Dav1dPicture pic{};
            const int got = dav1d_get_picture(dav1d_, &pic);
            if (got == 0) {
                parsed_.width = static_cast<u32>(pic.p.w);
                parsed_.height = static_cast<u32>(pic.p.h);
                dav1d_picture_to_rgba(pic, out_rgba);
                dav1d_picture_unref(&pic);
                return true;
            }
            if (got != DAV1D_ERR(EAGAIN) || video_index_ >= parsed_.video_packets.size()) {
                video_ended_ = true;
                return false;
            }

            const WebmPacket pkt = parsed_.video_packets[video_index_++];
            Dav1dData ddata{};
            u8* dst = dav1d_data_create(&ddata, pkt.size);
            if (dst == nullptr) {
                video_ended_ = true;
                return false;
            }
            std::memcpy(dst, bytes_.data() + pkt.offset, pkt.size);

            int rc = 0;
            do {
                rc = dav1d_send_data(dav1d_, &ddata);
            } while (rc == DAV1D_ERR(EAGAIN));
            if (rc < 0) {
                dav1d_data_unref(&ddata);
                video_ended_ = true;
                return false;
            }
        }
    }

    [[nodiscard]] bool decode_next_audio_pcm(std::vector<f32>& out_interleaved) override {
        out_interleaved.clear();
        if (opus_ == nullptr || audio_index_ >= parsed_.audio_packets.size()) return false;
        const WebmPacket pkt = parsed_.audio_packets[audio_index_++];
        constexpr int kMaxOpusFrame = 5760; // 120ms @ 48 kHz
        out_interleaved.resize(static_cast<usize>(kMaxOpusFrame) * parsed_.audio_channels);
        const int decoded =
            opus_decode_float(opus_, reinterpret_cast<const unsigned char*>(bytes_.data() + pkt.offset),
                              static_cast<opus_int32>(pkt.size), out_interleaved.data(), kMaxOpusFrame, 0);
        if (decoded < 0) {
            out_interleaved.clear();
            return false;
        }
        out_interleaved.resize(static_cast<usize>(decoded) * parsed_.audio_channels);
        return true;
    }

private:
    std::vector<byte> bytes_;
    WebmParsed parsed_;
    Dav1dContext* dav1d_ = nullptr;
    OpusDecoder* opus_ = nullptr;
    usize video_index_ = 0;
    usize audio_index_ = 0;
    bool video_ended_ = false;
};

} // namespace

Expected<AssetPayload, AssetError> decode_webm_container(ByteSpan raw) {
    WebmParsed parsed{};
    if (!parse_webm_container(raw, parsed)) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    AssetPayload out{};
    out.format = kFormatWebm;
    out.bytes.assign(raw.begin(), raw.end());
    return out;
}

Expected<std::unique_ptr<media::IMovieSource>, AssetError> open_webm_impl(std::vector<byte> owned) {
    WebmParsed parsed{};
    if (!parse_webm_container(ByteSpan{owned}, parsed)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    Dav1dSettings settings{};
    dav1d_default_settings(&settings);
    settings.n_threads = 2;
    Dav1dContext* dav1d = nullptr;
    if (dav1d_open(&dav1d, &settings) < 0 || dav1d == nullptr) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    OpusDecoder* opus = nullptr;
    if (parsed.has_opus) {
        int err = OPUS_OK;
        opus = opus_decoder_create(48000, static_cast<int>(parsed.audio_channels), &err);
        if (err != OPUS_OK || opus == nullptr) {
            dav1d_close(&dav1d);
            return std::unexpected(AssetError::DecodeFailed);
        }
    }

    return std::make_unique<WebmAv1MovieSource>(std::move(owned), std::move(parsed), dav1d, opus);
}

} // namespace core::detail

namespace media {

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(ByteSpan bytes) {
    return core::detail::open_webm_impl(std::vector<byte>(bytes.begin(), bytes.end()));
}

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(std::vector<byte> owned_bytes) {
    return core::detail::open_webm_impl(std::move(owned_bytes));
}

} // namespace media
