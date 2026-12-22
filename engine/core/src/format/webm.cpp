#include <engine/core/format_adapters.hpp>
#include <foundation/base/bytes.hpp>

#include "codecs.hpp"

#include <algorithm>
#include <cstring>
#include <dav1d/dav1d.h>
#include <memory>
#include <opus/opus.h>
#include <utility>
#include <vector>

namespace engine::core::detail {

namespace {

// Minimal EBML / Matroska (WebM) demuxer for AV1 (V_AV1) + Opus (A_OPUS) remastered cutscenes.
struct EbmlElem {
    u32 id = 0;
    usize header_len = 0;
    u64 data_size = 0;
    bool unknown_size = false;
};

bool read_ebml_id(ByteSpan data, usize pos, u32& out_id, usize& out_len) noexcept {
    if (pos >= data.size()) return false;
    const u8 first = static_cast<u8>(data[pos]);
    if (first == 0u) return false;
    usize len = 1;
    u8 mask = 0x80u;
    while (len <= 4u && (first & mask) == 0u) {
        mask >>= 1u;
        ++len;
    }
    if (len > 4u || pos + len > data.size()) return false;
    u32 id = 0;
    for (usize i = 0; i < len; ++i) {
        id = (id << 8u) | static_cast<u8>(data[pos + i]);
    }
    out_id = id;
    out_len = len;
    return true;
}

bool read_ebml_vint(ByteSpan data, usize pos, u64& out_val, usize& out_len, bool* is_unknown = nullptr) noexcept {
    if (pos >= data.size()) return false;
    const u8 first = static_cast<u8>(data[pos]);
    if (first == 0u) return false;
    usize len = 1;
    u8 mask = 0x80u;
    while (len <= 8u && (first & mask) == 0u) {
        mask >>= 1u;
        ++len;
    }
    if (len > 8u || pos + len > data.size()) return false;
    u64 val = static_cast<u64>(first & static_cast<u8>(mask - 1u));
    u64 all_ones = static_cast<u64>(mask - 1u);
    for (usize i = 1; i < len; ++i) {
        val = (val << 8u) | static_cast<u8>(data[pos + i]);
        all_ones = (all_ones << 8u) | 0xFFu;
    }
    if (is_unknown != nullptr) *is_unknown = (val == all_ones);
    out_val = val;
    out_len = len;
    return true;
}

bool read_ebml_elem(ByteSpan data, usize pos, EbmlElem& out) noexcept {
    usize id_len = 0;
    usize sz_len = 0;
    if (!read_ebml_id(data, pos, out.id, id_len)) return false;
    if (!read_ebml_vint(data, pos + id_len, out.data_size, sz_len, &out.unknown_size)) return false;
    out.header_len = id_len + sz_len;
    return true;
}

u64 read_ebml_uint(ByteSpan payload) noexcept {
    u64 v = 0;
    for (const byte b : payload) {
        v = (v << 8u) | static_cast<u8>(b);
    }
    return v;
}

f64 read_ebml_float(ByteSpan payload) noexcept {
    if (payload.size() == 4u) {
        u32 bits = static_cast<u32>(read_ebml_uint(payload));
        f32 f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        return static_cast<f64>(f);
    }
    if (payload.size() == 8u) {
        u64 bits = read_ebml_uint(payload);
        f64 d = 0.0;
        std::memcpy(&d, &bits, sizeof(d));
        return d;
    }
    return 0.0;
}

struct WebmPacket {
    usize offset = 0;
    usize size = 0;
};

struct WebmParsed {
    u32 width = 0;
    u32 height = 0;
    f64 framerate = 30.0;
    u64 video_track = 0;
    u64 audio_track = 0;
    u32 audio_sample_rate = 48000;
    u32 audio_channels = 2;
    bool has_av1 = false;
    bool has_opus = false;
    std::vector<WebmPacket> video_packets;
    std::vector<WebmPacket> audio_packets;
};

usize ebml_elem_end(usize limit, usize data_start, const EbmlElem& el) noexcept {
    return el.unknown_size ? limit : std::min(limit, data_start + static_cast<usize>(el.data_size));
}

void parse_video_element(ByteSpan payload, u32& pw, u32& ph) noexcept {
    usize vp = 0;
    while (vp < payload.size()) {
        EbmlElem vel{};
        if (!read_ebml_elem(payload, vp, vel)) break;
        const usize vs = vp + vel.header_len;
        const usize ve = ebml_elem_end(payload.size(), vs, vel);
        const ByteSpan vpl = payload.subspan(vs, ve - vs);
        if (vel.id == 0xB0u) pw = static_cast<u32>(read_ebml_uint(vpl));
        if (vel.id == 0xBAu) ph = static_cast<u32>(read_ebml_uint(vpl));
        vp = ve;
    }
}

void parse_audio_element(ByteSpan payload, u32& sample_rate, u32& channels) noexcept {
    usize ap = 0;
    while (ap < payload.size()) {
        EbmlElem ael{};
        if (!read_ebml_elem(payload, ap, ael)) break;
        const usize as = ap + ael.header_len;
        const usize ae = ebml_elem_end(payload.size(), as, ael);
        const ByteSpan apl = payload.subspan(as, ae - as);
        if (ael.id == 0xB5u) {
            const f64 sr = read_ebml_float(apl);
            if (sr > 0.0) sample_rate = static_cast<u32>(sr);
        } else if (ael.id == 0x9Fu) {
            const u64 ch = read_ebml_uint(apl);
            if (ch >= 1u && ch <= 2u) channels = static_cast<u32>(ch);
        }
        ap = ae;
    }
}

void apply_track_entry(const Str& codec_id, u64 track_num, u32 pw, u32 ph, u64 default_duration_ns, u32 sample_rate,
                       u32 channels, WebmParsed& out) {
    if (track_num == 0u) return;
    if (codec_id == "V_AV1") {
        out.has_av1 = true;
        out.video_track = track_num;
        if (pw > 0u) out.width = pw;
        if (ph > 0u) out.height = ph;
        if (default_duration_ns > 0u) {
            out.framerate = 1e9 / static_cast<f64>(default_duration_ns);
        }
    } else if (codec_id == "A_OPUS") {
        out.has_opus = true;
        out.audio_track = track_num;
        out.audio_sample_rate = sample_rate;
        out.audio_channels = channels;
    }
}

void parse_track_entry(ByteSpan buf, WebmParsed& out) {
    u64 track_num = 0;
    Str codec_id;
    u32 pw = 0;
    u32 ph = 0;
    u64 default_duration_ns = 0;
    u32 sample_rate = 48000;
    u32 channels = 2;

    usize pos = 0;
    while (pos < buf.size()) {
        EbmlElem el{};
        if (!read_ebml_elem(buf, pos, el)) break;
        const usize data_start = pos + el.header_len;
        const usize data_end = ebml_elem_end(buf.size(), data_start, el);
        const ByteSpan payload = buf.subspan(data_start, data_end - data_start);

        if (el.id == 0xD7u) { // TrackNumber
            track_num = read_ebml_uint(payload);
        } else if (el.id == 0x86u) { // CodecID
            codec_id.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        } else if (el.id == 0x23E383u) { // DefaultDuration (ns)
            default_duration_ns = read_ebml_uint(payload);
        } else if (el.id == 0xE0u) { // Video
            parse_video_element(payload, pw, ph);
        } else if (el.id == 0xE1u) { // Audio
            parse_audio_element(payload, sample_rate, channels);
        }
        pos = data_end;
    }

    apply_track_entry(codec_id, track_num, pw, ph, default_duration_ns, sample_rate, channels, out);
}

void collect_block_packet(ByteSpan root, usize block_off, usize block_len, WebmParsed& out) {
    if (block_len < 4u || block_off + block_len > root.size()) return;
    const ByteSpan blk = root.subspan(block_off, block_len);
    u64 track_num = 0;
    usize trk_len = 0;
    if (!read_ebml_vint(blk, 0u, track_num, trk_len)) return;
    const usize header_sz = trk_len + 3u; // track vint + int16 timecode + flags byte
    if (header_sz >= block_len) return;
    const u8 flags = static_cast<u8>(blk[trk_len + 2u]);
    const u8 lacing = static_cast<u8>((flags >> 1u) & 0x03u);
    if (lacing != 0u) return; // unlaced blocks (standard for WebM AV1/Opus)

    const WebmPacket pkt{block_off + header_sz, block_len - header_sz};
    if (track_num == out.video_track) {
        out.video_packets.push_back(pkt);
    } else if (track_num == out.audio_track) {
        out.audio_packets.push_back(pkt);
    }
}

void parse_tracks_element(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize tp = start;
    while (tp < end) {
        EbmlElem tel{};
        if (!read_ebml_elem(data, tp, tel)) break;
        const usize ts = tp + tel.header_len;
        const usize te = ebml_elem_end(end, ts, tel);
        if (tel.id == 0xAEu) {
            parse_track_entry(data.subspan(ts, te - ts), out);
        }
        tp = te;
    }
}

void parse_block_group(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize bp = start;
    while (bp < end) {
        EbmlElem bel{};
        if (!read_ebml_elem(data, bp, bel)) break;
        const usize bs = bp + bel.header_len;
        const usize be = ebml_elem_end(end, bs, bel);
        if (bel.id == 0xA1u) { // Block
            collect_block_packet(data, bs, be - bs, out);
        }
        bp = be;
    }
}

void parse_cluster_element(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize cp = start;
    while (cp < end) {
        EbmlElem cel{};
        if (!read_ebml_elem(data, cp, cel)) break;
        const usize cs = cp + cel.header_len;
        const usize ce = ebml_elem_end(end, cs, cel);
        if (cel.id == 0xA3u) { // SimpleBlock
            collect_block_packet(data, cs, ce - cs, out);
        } else if (cel.id == 0xA0u) { // BlockGroup
            parse_block_group(data, cs, ce, out);
        }
        cp = ce;
    }
}

bool parse_webm_container(ByteSpan data, WebmParsed& out) {
    if (data.size() < 16u) return false;
    EbmlElem ebml{};
    if (!read_ebml_elem(data, 0u, ebml) || ebml.id != 0x1A45DFA3u) return false;
    usize pos = ebml.header_len + static_cast<usize>(ebml.data_size);
    if (pos >= data.size()) return false;

    EbmlElem seg{};
    if (!read_ebml_elem(data, pos, seg) || seg.id != 0x18538067u) return false;
    pos += seg.header_len;
    const usize seg_end = ebml_elem_end(data.size(), pos, seg);

    while (pos < seg_end) {
        EbmlElem el{};
        if (!read_ebml_elem(data, pos, el)) break;
        const usize start = pos + el.header_len;
        const usize end = ebml_elem_end(seg_end, start, el);

        if (el.id == 0x1654AE6Bu) { // Tracks
            parse_tracks_element(data, start, end, out);
        } else if (el.id == 0x1F43B675u) { // Cluster
            parse_cluster_element(data, start, end, out);
        }
        pos = end;
    }

    return out.has_av1;
}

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

class WebmAv1MovieSource final : public IMovieSource {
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

    [[nodiscard]] MovieCodec codec() const noexcept override { return MovieCodec::Av1Webm; }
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
            if (got != DAV1D_ERR(EAGAIN)) {
                video_ended_ = true;
                return false;
            }

            if (video_index_ >= parsed_.video_packets.size()) {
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

Expected<std::unique_ptr<IMovieSource>, AssetError> open_webm_impl(std::vector<byte> owned) {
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

} // namespace engine::core::detail

namespace engine::media {

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(ByteSpan bytes) {
    return engine::core::detail::open_webm_impl(std::vector<byte>(bytes.begin(), bytes.end()));
}

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(std::vector<byte> owned_bytes) {
    return engine::core::detail::open_webm_impl(std::move(owned_bytes));
}

} // namespace engine::media
