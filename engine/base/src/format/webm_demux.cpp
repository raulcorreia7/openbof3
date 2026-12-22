#include <engine/base/strings.hpp>

#include "webm_internal.hpp"

#include <algorithm>
#include <cstring>

namespace core::detail {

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

} // namespace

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

} // namespace core::detail
