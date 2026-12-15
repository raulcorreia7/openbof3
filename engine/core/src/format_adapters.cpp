#include <engine/core/format_adapters.hpp>
#include <engine/core/lru_cache.hpp>
#include <engine/core/vfs.hpp>
#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dav1d/dav1d.h>
#include <limits>
#include <memory>
#include <mutex>
#include <opus/opus.h>

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wconversion"
#  pragma GCC diagnostic ignored "-Wsign-conversion"
#  pragma GCC diagnostic ignored "-Wunused-function"
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#  pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

// NOLINTBEGIN(bugprone-reserved-identifier)
#ifndef __clang_analyzer__
#  define WUFFS_IMPLEMENTATION
#endif
#define WUFFS_CONFIG__STATIC_FUNCTIONS
#define WUFFS_CONFIG__MODULES
#define WUFFS_CONFIG__MODULE__BASE
#define WUFFS_CONFIG__MODULE__ADLER32
#define WUFFS_CONFIG__MODULE__CRC32
#define WUFFS_CONFIG__MODULE__DEFLATE
#define WUFFS_CONFIG__MODULE__ZLIB
#define WUFFS_CONFIG__MODULE__LZW
#define WUFFS_CONFIG__MODULE__VP8
#define WUFFS_CONFIG__MODULE__PNG
#define WUFFS_CONFIG__MODULE__JPEG
#define WUFFS_CONFIG__MODULE__BMP
#define WUFFS_CONFIG__MODULE__GIF
#define WUFFS_CONFIG__MODULE__TARGA
#define WUFFS_CONFIG__MODULE__WEBP
#define WUFFS_CONFIG__MODULE__QOI
#include <wuffs-v0.4.c> // NOLINT(bugprone-suspicious-include)
// NOLINTEND(bugprone-reserved-identifier)

#ifndef __clang_analyzer__
#  define STB_IMAGE_IMPLEMENTATION
#endif
#define STBI_NO_STDIO
#define STBI_NO_PNG
#define STBI_NO_JPEG
#define STBI_NO_BMP
#define STBI_NO_GIF
#define STBI_NO_TGA
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

#ifndef __clang_analyzer__
#  define CGLTF_IMPLEMENTATION
#endif
#include <cgltf.h>

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic pop
#endif

namespace engine::core {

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
        const usize data_end =
            el.unknown_size ? buf.size() : std::min(buf.size(), data_start + static_cast<usize>(el.data_size));
        const ByteSpan payload = buf.subspan(data_start, data_end - data_start);

        if (el.id == 0xD7u) { // TrackNumber
            track_num = read_ebml_uint(payload);
        } else if (el.id == 0x86u) { // CodecID
            codec_id.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        } else if (el.id == 0x23E383u) { // DefaultDuration (ns)
            default_duration_ns = read_ebml_uint(payload);
        } else if (el.id == 0xE0u) { // Video
            usize vp = 0;
            while (vp < payload.size()) {
                EbmlElem vel{};
                if (!read_ebml_elem(payload, vp, vel)) break;
                const usize vs = vp + vel.header_len;
                const usize ve = vel.unknown_size ? payload.size()
                                                  : std::min(payload.size(), vs + static_cast<usize>(vel.data_size));
                const ByteSpan vpl = payload.subspan(vs, ve - vs);
                if (vel.id == 0xB0u) pw = static_cast<u32>(read_ebml_uint(vpl));
                if (vel.id == 0xBAu) ph = static_cast<u32>(read_ebml_uint(vpl));
                vp = ve;
            }
        } else if (el.id == 0xE1u) { // Audio
            usize ap = 0;
            while (ap < payload.size()) {
                EbmlElem ael{};
                if (!read_ebml_elem(payload, ap, ael)) break;
                const usize as = ap + ael.header_len;
                const usize ae = ael.unknown_size ? payload.size()
                                                  : std::min(payload.size(), as + static_cast<usize>(ael.data_size));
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
        pos = data_end;
    }

    if (codec_id == "V_AV1" && track_num != 0u) {
        out.has_av1 = true;
        out.video_track = track_num;
        if (pw > 0u) out.width = pw;
        if (ph > 0u) out.height = ph;
        if (default_duration_ns > 0u) {
            out.framerate = 1e9 / static_cast<f64>(default_duration_ns);
        }
    } else if (codec_id == "A_OPUS" && track_num != 0u) {
        out.has_opus = true;
        out.audio_track = track_num;
        out.audio_sample_rate = sample_rate;
        out.audio_channels = channels;
    }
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

bool parse_webm_container(ByteSpan data, WebmParsed& out) {
    if (data.size() < 16u) return false;
    EbmlElem ebml{};
    if (!read_ebml_elem(data, 0u, ebml) || ebml.id != 0x1A45DFA3u) return false;
    usize pos = ebml.header_len + static_cast<usize>(ebml.data_size);
    if (pos >= data.size()) return false;

    EbmlElem seg{};
    if (!read_ebml_elem(data, pos, seg) || seg.id != 0x18538067u) return false;
    pos += seg.header_len;
    const usize seg_end =
        seg.unknown_size ? data.size() : std::min(data.size(), pos + static_cast<usize>(seg.data_size));

    while (pos < seg_end) {
        EbmlElem el{};
        if (!read_ebml_elem(data, pos, el)) break;
        const usize start = pos + el.header_len;
        const usize end = el.unknown_size ? seg_end : std::min(seg_end, start + static_cast<usize>(el.data_size));

        if (el.id == 0x1654AE6Bu) { // Tracks
            usize tp = start;
            while (tp < end) {
                EbmlElem tel{};
                if (!read_ebml_elem(data, tp, tel)) break;
                const usize ts = tp + tel.header_len;
                const usize te = tel.unknown_size ? end : std::min(end, ts + static_cast<usize>(tel.data_size));
                if (tel.id == 0xAEu) {
                    parse_track_entry(data.subspan(ts, te - ts), out);
                }
                tp = te;
            }
        } else if (el.id == 0x1F43B675u) { // Cluster
            usize cp = start;
            while (cp < end) {
                EbmlElem cel{};
                if (!read_ebml_elem(data, cp, cel)) break;
                const usize cs = cp + cel.header_len;
                const usize ce = cel.unknown_size ? end : std::min(end, cs + static_cast<usize>(cel.data_size));
                if (cel.id == 0xA3u) { // SimpleBlock
                    collect_block_packet(data, cs, ce - cs, out);
                } else if (cel.id == 0xA0u) { // BlockGroup
                    usize bp = cs;
                    while (bp < ce) {
                        EbmlElem bel{};
                        if (!read_ebml_elem(data, bp, bel)) break;
                        const usize bs = bp + bel.header_len;
                        const usize be = bel.unknown_size ? ce : std::min(ce, bs + static_cast<usize>(bel.data_size));
                        if (bel.id == 0xA1u) { // Block
                            collect_block_packet(data, bs, be - bs, out);
                        }
                        bp = be;
                    }
                }
                cp = ce;
            }
        }
        pos = end;
    }

    return out.has_av1;
}

inline u8 clamp_u8(i32 v) noexcept {
    return static_cast<u8>(std::clamp(v, 0, 255));
}

void dav1d_picture_to_rgba(const Dav1dPicture& pic, std::vector<byte>& out_rgba) {
    const usize w = static_cast<usize>(pic.p.w);
    const usize h = static_cast<usize>(pic.p.h);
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
            uint8_t* dst = dav1d_data_create(&ddata, pkt.size);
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

constexpr u32 kMaxImageDimension = 16384u;
constexpr u64 kMaxImagePixels = u64{64} * 1024u * 1024u; // 64M pixels (256 MiB RGBA8 max)
constexpr u64 kMaxWuffsWorkbufBytes = u64{64} * 1024u * 1024u;
constexpr usize kMaxRetainedWuffsWorkbufBytes = usize{4} * 1024u * 1024u;

[[nodiscard]] constexpr bool image_dimensions_allowed(u64 w, u64 h) noexcept {
    if (w == 0u || h == 0u || w > kMaxImageDimension || h > kMaxImageDimension) return false;
    return w <= (kMaxImagePixels / h);
}

[[nodiscard]] bool has_png_signature(ByteSpan raw) noexcept {
    static constexpr u8 kPngSig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    return raw.size() >= sizeof(kPngSig) && std::memcmp(raw.data(), kPngSig, sizeof(kPngSig)) == 0;
}

struct WuffsFreeDeleter {
    void operator()(void* p) const noexcept {
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,hicpp-no-malloc)
        std::free(p);
    }
};

template <class T> using WuffsUniquePtr = std::unique_ptr<T, WuffsFreeDeleter>;

struct ThreadWuffsScratch {
    WuffsUniquePtr<wuffs_png__decoder> png;
    WuffsUniquePtr<wuffs_jpeg__decoder> jpeg;
    WuffsUniquePtr<wuffs_bmp__decoder> bmp;
    WuffsUniquePtr<wuffs_gif__decoder> gif;
    WuffsUniquePtr<wuffs_targa__decoder> tga;
    WuffsUniquePtr<wuffs_webp__decoder> webp;
    WuffsUniquePtr<wuffs_qoi__decoder> qoi;
    std::vector<uint8_t> workbuf;
};

struct WorkbufCapGuard {
    std::vector<uint8_t>& buf;
    ~WorkbufCapGuard() {
        if (buf.capacity() > kMaxRetainedWuffsWorkbufBytes) {
            std::vector<uint8_t>{}.swap(buf);
        }
    }
};

wuffs_base__image_decoder* init_wuffs_decoder_for_fourcc(ThreadWuffsScratch& tls, i32 fourcc,
                                                         bool& recognized_by_wuffs) {
    wuffs_base__status status = wuffs_base__make_status(nullptr);
    switch (fourcc) {
    case WUFFS_BASE__FOURCC__PNG:
        recognized_by_wuffs = true;
        if (!tls.png) tls.png.reset(wuffs_png__decoder__alloc());
        if (!tls.png) return nullptr;
        status = wuffs_png__decoder__initialize(tls.png.get(), sizeof__wuffs_png__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_png__decoder__upcast_as__wuffs_base__image_decoder(tls.png.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__JPEG:
        recognized_by_wuffs = true;
        if (!tls.jpeg) tls.jpeg.reset(wuffs_jpeg__decoder__alloc());
        if (!tls.jpeg) return nullptr;
        status = wuffs_jpeg__decoder__initialize(tls.jpeg.get(), sizeof__wuffs_jpeg__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_jpeg__decoder__upcast_as__wuffs_base__image_decoder(tls.jpeg.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__BMP:
        recognized_by_wuffs = true;
        if (!tls.bmp) tls.bmp.reset(wuffs_bmp__decoder__alloc());
        if (!tls.bmp) return nullptr;
        status = wuffs_bmp__decoder__initialize(tls.bmp.get(), sizeof__wuffs_bmp__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_bmp__decoder__upcast_as__wuffs_base__image_decoder(tls.bmp.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__GIF:
        recognized_by_wuffs = true;
        if (!tls.gif) tls.gif.reset(wuffs_gif__decoder__alloc());
        if (!tls.gif) return nullptr;
        status = wuffs_gif__decoder__initialize(tls.gif.get(), sizeof__wuffs_gif__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_gif__decoder__upcast_as__wuffs_base__image_decoder(tls.gif.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__TGA:
        recognized_by_wuffs = true;
        if (!tls.tga) tls.tga.reset(wuffs_targa__decoder__alloc());
        if (!tls.tga) return nullptr;
        status = wuffs_targa__decoder__initialize(tls.tga.get(), sizeof__wuffs_targa__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_targa__decoder__upcast_as__wuffs_base__image_decoder(tls.tga.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__WEBP:
        recognized_by_wuffs = true;
        if (!tls.webp) tls.webp.reset(wuffs_webp__decoder__alloc());
        if (!tls.webp) return nullptr;
        status = wuffs_webp__decoder__initialize(tls.webp.get(), sizeof__wuffs_webp__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_webp__decoder__upcast_as__wuffs_base__image_decoder(tls.webp.get())
                   : nullptr;
    case WUFFS_BASE__FOURCC__QOI:
        recognized_by_wuffs = true;
        if (!tls.qoi) tls.qoi.reset(wuffs_qoi__decoder__alloc());
        if (!tls.qoi) return nullptr;
        status = wuffs_qoi__decoder__initialize(tls.qoi.get(), sizeof__wuffs_qoi__decoder(), WUFFS_VERSION, 0);
        return wuffs_base__status__is_ok(&status)
                   ? wuffs_qoi__decoder__upcast_as__wuffs_base__image_decoder(tls.qoi.get())
                   : nullptr;
    default:
        recognized_by_wuffs = false;
        return nullptr;
    }
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_wuffs(ByteSpan raw, bool& recognized_by_wuffs) {
    recognized_by_wuffs = false;
    auto* raw_ptr = const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(raw.data()));
    const i32 fourcc = wuffs_base__magic_number_guess_fourcc(wuffs_base__make_slice_u8(raw_ptr, raw.size()), true);

    thread_local ThreadWuffsScratch tls{};
    wuffs_base__image_decoder* dec = init_wuffs_decoder_for_fourcc(tls, fourcc, recognized_by_wuffs);
    if (dec == nullptr) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__io_buffer src = wuffs_base__ptr_u8__reader(raw_ptr, raw.size(), true);
    wuffs_base__image_config imgcfg{};
    wuffs_base__status status = wuffs_base__image_decoder__decode_image_config(dec, &imgcfg, &src);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    const u32 w = wuffs_base__pixel_config__width(&imgcfg.pixcfg);
    const u32 h = wuffs_base__pixel_config__height(&imgcfg.pixcfg);
    if (!image_dimensions_allowed(w, h)) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__pixel_config dst_pixcfg{};
    wuffs_base__pixel_config__set(&dst_pixcfg, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL,
                                  WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, w, h);

    const wuffs_base__range_ii_u64 wb_range = wuffs_base__image_decoder__workbuf_len(dec);
    if (wuffs_base__range_ii_u64__is_empty(&wb_range) || wb_range.max_incl > kMaxWuffsWorkbufBytes) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    WorkbufCapGuard cap_guard{tls.workbuf};
    tls.workbuf.resize(static_cast<usize>(wb_range.max_incl));

    auto img = std::make_shared<DecodedImage>();
    img->width = w;
    img->height = h;
    img->channels = 4;
    img->rgba8.assign(static_cast<usize>(w) * static_cast<usize>(h) * 4u, byte{0});

    wuffs_base__pixel_buffer pixbuf{};
    status = wuffs_base__pixel_buffer__set_from_slice(
        &pixbuf, &dst_pixcfg,
        wuffs_base__make_slice_u8(reinterpret_cast<uint8_t*>(img->rgba8.data()), img->rgba8.size()));
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    wuffs_base__frame_config frame_cfg{};
    status = wuffs_base__image_decoder__decode_frame_config(dec, &frame_cfg, &src);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    status = wuffs_base__image_decoder__decode_frame(dec, &pixbuf, &src, WUFFS_BASE__PIXEL_BLEND__SRC,
                                                     wuffs_base__make_slice_u8(tls.workbuf.data(), tls.workbuf.size()),
                                                     nullptr);
    if (!wuffs_base__status__is_ok(&status)) return std::unexpected(AssetError::DecodeFailed);

    return img;
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_stb_fallback(ByteSpan raw) {
    // Strictly guarded fallback for exotic formats Wuffs does not handle (e.g., PNM/PPM/PGM, PSD, HDR, PIC):
    // enforce INT_MAX length and stbi_info_from_memory dimension/pixel caps BEFORE stbi_load_from_memory.
    if (raw.size() > static_cast<usize>(std::numeric_limits<int>::max())) {
        return std::unexpected(AssetError::DecodeFailed);
    }
    const auto* raw_bytes = reinterpret_cast<const stbi_uc*>(raw.data());
    const auto raw_len = static_cast<int>(raw.size());

    int info_w = 0;
    int info_h = 0;
    int info_comp = 0;
    if (stbi_info_from_memory(raw_bytes, raw_len, &info_w, &info_h, &info_comp) == 0 || info_w <= 0 || info_h <= 0 ||
        !image_dimensions_allowed(static_cast<u64>(info_w), static_cast<u64>(info_h))) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc* pixels = stbi_load_from_memory(raw_bytes, raw_len, &w, &h, &comp, 4);
    if (pixels == nullptr || w <= 0 || h <= 0 || !image_dimensions_allowed(static_cast<u64>(w), static_cast<u64>(h))) {
        if (pixels != nullptr) stbi_image_free(pixels);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto img = std::make_shared<DecodedImage>();
    img->width = static_cast<u32>(w);
    img->height = static_cast<u32>(h);
    img->channels = 4;
    const usize byte_count = static_cast<usize>(w) * static_cast<usize>(h) * 4u;
    img->rgba8.resize(byte_count);
    std::memcpy(img->rgba8.data(), pixels, byte_count);
    stbi_image_free(pixels);
    return img;
}

Expected<std::shared_ptr<DecodedImage>, AssetError> decode_image_rgba8(ByteSpan raw) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);

    bool recognized_by_wuffs = false;
    auto wuffs_img = decode_image_wuffs(raw, recognized_by_wuffs);
    if (wuffs_img.has_value()) {
        return wuffs_img;
    }
    // Never fall through to stb_image when Wuffs recognized the format (PNG/JPEG/BMP/GIF/TGA/WebP/QOI)
    // and rejected an oversized, corrupt, or malicious image.
    if (recognized_by_wuffs || has_png_signature(raw)) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    return decode_image_stb_fallback(raw);
}

Expected<AssetPayload, AssetError> decode_image_payload(StrId fmt, ByteSpan raw) {
    auto img = decode_image_rgba8(raw);
    if (!img.has_value()) {
        return std::unexpected(img.error());
    }
    AssetPayload out{};
    out.format = fmt;
    out.custom = std::move(*img);
    return out;
}

Expected<AssetPayload, AssetError> decode_png(ByteSpan raw) {
    return decode_image_payload(kFormatPng, raw);
}

Expected<AssetPayload, AssetError> decode_ktx2(ByteSpan raw) {
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    if (raw.size() < 80u || std::memcmp(raw.data(), kKtx2Magic, 12) != 0) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto read_u32 = [&](usize off) noexcept -> u32 { return foundation::base::load_le<u32>(raw.data() + off); };
    auto read_u64 = [&](usize off) noexcept -> u64 { return foundation::base::load_le<u64>(raw.data() + off); };

    auto hdr = std::make_shared<DecodedKtx2Header>();
    hdr->vk_format = read_u32(12);
    hdr->type_size = read_u32(16);
    hdr->pixel_width = read_u32(20);
    hdr->pixel_height = read_u32(24);
    hdr->pixel_depth = read_u32(28);
    hdr->layer_count = read_u32(32);
    hdr->face_count = read_u32(36);
    hdr->level_count = read_u32(40);
    hdr->supercompression_scheme = read_u32(44);

    if (hdr->pixel_width == 0u || hdr->pixel_height == 0u) {
        return std::unexpected(AssetError::DecodeFailed);
    }

    const u32 level_entries = std::max(1u, hdr->level_count);
    const usize level_table_end = 80u + static_cast<usize>(level_entries) * 24u;
    if (raw.size() >= level_table_end) {
        hdr->levels.reserve(level_entries);
        for (u32 i = 0; i < level_entries; ++i) {
            const usize off = 80u + static_cast<usize>(i) * 24u;
            const DecodedKtx2Level lvl{read_u64(off), read_u64(off + 8u), read_u64(off + 16u)};
            if (lvl.byte_offset + lvl.byte_length > raw.size()) {
                return std::unexpected(AssetError::DecodeFailed);
            }
            hdr->levels.push_back(lvl);
        }

        // Decode uncompressed or Zstd-supercompressed RGBA8/SRGB8_ALPHA8 (VkFormat 37 / 43) level 0.
        const bool is_rgba8 = (hdr->vk_format == 37u || hdr->vk_format == 43u);
        if (is_rgba8 && !hdr->levels.empty() && hdr->levels[0].byte_length > 0u) {
            const auto& l0 = hdr->levels[0];
            const ByteSpan slice = raw.subspan(static_cast<usize>(l0.byte_offset), static_cast<usize>(l0.byte_length));
            const usize expected_rgba =
                static_cast<usize>(hdr->pixel_width) * static_cast<usize>(hdr->pixel_height) * 4u;
            if (hdr->supercompression_scheme == 0u && slice.size() == expected_rgba) {
                hdr->rgba8_level0.assign(slice.begin(), slice.end());
            } else if (hdr->supercompression_scheme == 2u) {
                auto inflated = zstd_decompress(slice, expected_rgba);
                if (!inflated || inflated->size() != expected_rgba) {
                    return std::unexpected(AssetError::DecodeFailed);
                }
                hdr->rgba8_level0 = std::move(*inflated);
            }
        }
    }

    AssetPayload out{};
    out.format = kFormatKtx2;
    // Avoid duplicating uncompressed/decoded RGBA8 bytes in both out.bytes and hdr->rgba8_level0.
    if (hdr->rgba8_level0.empty()) {
        out.bytes.assign(raw.begin(), raw.end());
    }
    out.custom = std::move(hdr);
    return out;
}

Expected<AssetPayload, AssetError> decode_gltf(ByteSpan raw) {
    if (raw.empty()) return std::unexpected(AssetError::DecodeFailed);

    cgltf_options options{};
    cgltf_data* data = nullptr;
    const cgltf_result rc = cgltf_parse(&options, raw.data(), raw.size(), &data);
    if (rc != cgltf_result_success || data == nullptr) {
        if (data != nullptr) cgltf_free(data);
        return std::unexpected(AssetError::DecodeFailed);
    }

    auto summary = std::make_shared<DecodedModelSummary>();
    summary->mesh_count = data->meshes_count;
    summary->node_count = data->nodes_count;
    summary->material_count = data->materials_count;
    cgltf_free(data);

    AssetPayload out{};
    out.format = kFormatGltf;
    out.custom = std::move(summary);
    return out;
}

Expected<AssetPayload, AssetError> decode_csv(ByteSpan raw) {
    auto csv = std::make_shared<DecodedCsv>();
    const StrView text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    std::vector<Str> row;
    Str cell;
    for (char ch : text) {
        if (ch == '\r') continue;
        if (ch == ',') {
            row.push_back(std::move(cell));
            cell.clear();
        } else if (ch == '\n') {
            row.push_back(std::move(cell));
            cell.clear();
            if (!row.empty()) csv->rows.push_back(std::move(row));
            row.clear();
        } else {
            cell.push_back(ch);
        }
    }
    if (!cell.empty() || !row.empty()) {
        row.push_back(std::move(cell));
        csv->rows.push_back(std::move(row));
    }

    AssetPayload out{};
    out.format = kFormatCsv;
    out.custom = std::move(csv);
    return out;
}

Expected<AssetPayload, AssetError> decode_text_passthrough(StrId fmt, ByteSpan raw) {
    AssetPayload out{};
    out.format = fmt;
    out.text.resize(raw.size());
    if (!raw.empty()) std::memcpy(out.text.data(), raw.data(), raw.size());
    return out;
}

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

template <class Target> void register_standard_adapters_impl(Target& target) {
    target.register_adapter(kFormatPng, &decode_png);
    target.register_adapter(kFormatJpeg, [](ByteSpan raw) { return decode_image_payload(kFormatJpeg, raw); });
    target.register_adapter(kFormatJpg, [](ByteSpan raw) { return decode_image_payload(kFormatJpg, raw); });
    target.register_adapter(kFormatBmp, [](ByteSpan raw) { return decode_image_payload(kFormatBmp, raw); });
    target.register_adapter(kFormatGif, [](ByteSpan raw) { return decode_image_payload(kFormatGif, raw); });
    target.register_adapter(kFormatTga, [](ByteSpan raw) { return decode_image_payload(kFormatTga, raw); });
    target.register_adapter(kFormatWebp, [](ByteSpan raw) { return decode_image_payload(kFormatWebp, raw); });
    target.register_adapter(kFormatQoi, [](ByteSpan raw) { return decode_image_payload(kFormatQoi, raw); });
    target.register_adapter(kFormatImage, [](ByteSpan raw) { return decode_image_payload(kFormatImage, raw); });
    target.register_adapter(kFormatKtx2, &decode_ktx2);
    target.register_adapter(kFormatGltf, &decode_gltf);
    target.register_adapter(kFormatWebm, &decode_webm_container);
    target.register_adapter(kFormatToml, [](ByteSpan raw) { return decode_text_passthrough(kFormatToml, raw); });
    target.register_adapter(kFormatJson, [](ByteSpan raw) { return decode_text_passthrough(kFormatJson, raw); });
    target.register_adapter(kFormatCsv, &decode_csv);
}

} // namespace

void register_standard_format_adapters(FormatAdapterRegistry& registry) {
    register_standard_adapters_impl(registry);
}

void register_standard_format_adapters(AssetStore& store) {
    register_standard_adapters_impl(store);
}

struct AsyncTextureDecoder::Impl {
    JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    BoundedLruCache<StrId, std::shared_ptr<const DecodedImage>> cache;
    ankerl::unordered_dense::set<StrId> in_flight;
    u64 active_jobs = 0u;
    std::atomic<u64> completed_decodes{0u};

    Impl(JobSystem& js, usize max_entries, usize max_bytes) : jobs(js), cache(max_entries, max_bytes) {}
};

AsyncTextureDecoder::AsyncTextureDecoder(JobSystem& jobs, usize max_entries, usize max_bytes)
    : impl_(std::make_unique<Impl>(jobs, max_entries, max_bytes)) {}

AsyncTextureDecoder::~AsyncTextureDecoder() {
    wait_all();
}

bool AsyncTextureDecoder::prefetch_png(StrId asset_id, std::vector<byte> encoded_png) {
    if (encoded_png.empty()) return false;
    {
        std::scoped_lock lock(impl_->mtx);
        if (impl_->cache.contains(asset_id) || impl_->in_flight.contains(asset_id)) {
            return false;
        }
        impl_->in_flight.insert(asset_id);
        ++impl_->active_jobs;
    }

    auto shared_bytes = std::make_shared<std::vector<byte>>(std::move(encoded_png));
    Impl* impl = impl_.get();
    impl->jobs.submit_async([impl, asset_id, shared_bytes = std::move(shared_bytes)](u32) {
        std::shared_ptr<const DecodedImage> decoded_img;
        auto decoded = decode_png(ByteSpan{shared_bytes->data(), shared_bytes->size()});
        if (decoded && decoded->custom) {
            decoded_img = std::static_pointer_cast<const DecodedImage>(decoded->custom);
        }

        {
            std::scoped_lock lock(impl->mtx);
            impl->in_flight.erase(asset_id);
            if (decoded_img) {
                const usize cost = decoded_img->rgba8.size() + sizeof(DecodedImage);
                (void)impl->cache.put(asset_id, std::move(decoded_img), cost);
                impl->completed_decodes.fetch_add(1u, std::memory_order_relaxed);
            }
            --impl->active_jobs;
            impl->cv.notify_all();
        }
    });
    return true;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::try_get(StrId asset_id) {
    std::scoped_lock lock(impl_->mtx);
    auto* found = impl_->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::wait_for(StrId asset_id) {
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this, asset_id] { return !impl_->in_flight.contains(asset_id); });
    auto* found = impl_->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

bool AsyncTextureDecoder::invalidate(StrId asset_id) {
    std::scoped_lock lock(impl_->mtx);
    return impl_->cache.erase(asset_id);
}

void AsyncTextureDecoder::clear() {
    wait_all();
    std::scoped_lock lock(impl_->mtx);
    impl_->cache.clear();
}

void AsyncTextureDecoder::wait_all() {
    if (!impl_) return;
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this] { return impl_->active_jobs == 0u; });
}

AsyncTextureCacheStats AsyncTextureDecoder::stats() const {
    std::scoped_lock lock(impl_->mtx);
    const LruCacheStats s = impl_->cache.stats();
    return AsyncTextureCacheStats{s.entries,
                                  s.bytes_used,
                                  s.max_bytes,
                                  s.hits,
                                  s.misses,
                                  s.evictions,
                                  impl_->completed_decodes.load(std::memory_order_relaxed)};
}

} // namespace engine::core

namespace engine::media {

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(ByteSpan bytes) {
    return engine::core::open_webm_impl(std::vector<byte>(bytes.begin(), bytes.end()));
}

Expected<std::unique_ptr<IMovieSource>, AssetError> open_movie(std::vector<byte> owned_bytes) {
    return engine::core::open_webm_impl(std::move(owned_bytes));
}

cstr image_decoder_backend_name() noexcept {
    return "wuffs";
}

cstr mesh_decoder_backend_name() noexcept {
    return "cgltf";
}

cstr ktx2_decoder_backend_name() noexcept {
    return "builtin";
}

} // namespace engine::media
