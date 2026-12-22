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

constexpr u8 kEbmlVintMarkerInit = 0x80u;
constexpr u64 kEbmlByteMask = 0xFFu;
constexpr usize kEbmlMaxIdBytes = 4u;
constexpr usize kEbmlMaxVintBytes = 8u;
constexpr usize kEbmlFloat32Bytes = 4u;
constexpr usize kEbmlFloat64Bytes = 8u;
constexpr usize kEbmlMinBlockBytes = 4u;
constexpr usize kEbmlMinContainerBytes = 16u;
constexpr f64 kNanosecondsPerSecond = 1e9;

bool ReadEbmlId(ByteSpan data, usize pos, u32& out_id, usize& out_len) noexcept {
    if (pos >= data.size()) return false;
    const u8 first = static_cast<u8>(data[pos]);
    if (first == 0u) return false;
    usize len = 1;
    u8 mask = kEbmlVintMarkerInit;
    while (len <= kEbmlMaxIdBytes && (first & mask) == 0u) {
        mask >>= 1u;
        ++len;
    }
    if (len > kEbmlMaxIdBytes || pos + len > data.size()) return false;
    u32 id = 0;
    for (usize i = 0; i < len; ++i) {
        id = (id << kBitsPerByte) | static_cast<u8>(data[pos + i]);
    }
    out_id = id;
    out_len = len;
    return true;
}

bool ReadEbmlVint(ByteSpan data, usize pos, u64& out_val, usize& out_len, bool* is_unknown = nullptr) noexcept {
    if (pos >= data.size()) return false;
    const u8 first = static_cast<u8>(data[pos]);
    if (first == 0u) return false;
    usize len = 1;
    u8 mask = kEbmlVintMarkerInit;
    while (len <= kEbmlMaxVintBytes && (first & mask) == 0u) {
        mask >>= 1u;
        ++len;
    }
    if (len > kEbmlMaxVintBytes || pos + len > data.size()) return false;
    u64 val = static_cast<u64>(first & static_cast<u8>(mask - 1u));
    u64 all_ones = static_cast<u64>(mask - 1u);
    for (usize i = 1; i < len; ++i) {
        val = (val << kBitsPerByte) | static_cast<u8>(data[pos + i]);
        all_ones = (all_ones << kBitsPerByte) | kEbmlByteMask;
    }
    if (is_unknown != nullptr) *is_unknown = (val == all_ones);
    out_val = val;
    out_len = len;
    return true;
}

bool ReadEbmlElem(ByteSpan data, usize pos, EbmlElem& out) noexcept {
    usize id_len = 0;
    usize sz_len = 0;
    if (!ReadEbmlId(data, pos, out.id, id_len)) return false;
    if (!ReadEbmlVint(data, pos + id_len, out.data_size, sz_len, &out.unknown_size)) return false;
    out.header_len = id_len + sz_len;
    return true;
}

u64 ReadEbmlUint(ByteSpan payload) noexcept {
    u64 v = 0;
    for (const byte b : payload) {
        v = (v << kBitsPerByte) | static_cast<u8>(b);
    }
    return v;
}

f64 ReadEbmlFloat(ByteSpan payload) noexcept {
    if (payload.size() == kEbmlFloat32Bytes) {
        u32 bits = static_cast<u32>(ReadEbmlUint(payload));
        f32 f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        return static_cast<f64>(f);
    }
    if (payload.size() == kEbmlFloat64Bytes) {
        u64 bits = ReadEbmlUint(payload);
        f64 d = 0.0;
        std::memcpy(&d, &bits, sizeof(d));
        return d;
    }
    return 0.0;
}

usize EbmlElemEnd(usize limit, usize data_start, const EbmlElem& el) noexcept {
    return el.unknown_size ? limit : std::min(limit, data_start + static_cast<usize>(el.data_size));
}

void ParseVideoElement(ByteSpan payload, u32& pw, u32& ph) noexcept {
    usize vp = 0;
    while (vp < payload.size()) {
        EbmlElem vel{};
        if (!ReadEbmlElem(payload, vp, vel)) break;
        const usize vs = vp + vel.header_len;
        const usize ve = EbmlElemEnd(payload.size(), vs, vel);
        const ByteSpan vpl = payload.subspan(vs, ve - vs);
        if (vel.id == kEbmlIdPixelWidth) pw = static_cast<u32>(ReadEbmlUint(vpl));
        if (vel.id == kEbmlIdPixelHeight) ph = static_cast<u32>(ReadEbmlUint(vpl));
        vp = ve;
    }
}

void ParseAudioElement(ByteSpan payload, u32& sample_rate, u32& channels) noexcept {
    usize ap = 0;
    while (ap < payload.size()) {
        EbmlElem ael{};
        if (!ReadEbmlElem(payload, ap, ael)) break;
        const usize as = ap + ael.header_len;
        const usize ae = EbmlElemEnd(payload.size(), as, ael);
        const ByteSpan apl = payload.subspan(as, ae - as);
        if (ael.id == kEbmlIdSamplingFreq) {
            const f64 sr = ReadEbmlFloat(apl);
            if (sr > 0.0) sample_rate = static_cast<u32>(sr);
        } else if (ael.id == kEbmlIdChannels) {
            const u64 ch = ReadEbmlUint(apl);
            if (ch >= 1u && ch <= 2u) channels = static_cast<u32>(ch);
        }
        ap = ae;
    }
}

void ApplyTrackEntry(const Str& codec_id, u64 track_num, u32 pw, u32 ph, u64 default_duration_ns, u32 sample_rate,
                     u32 channels, WebmParsed& out) {
    if (track_num == 0u) return;
    if (codec_id == "V_AV1") {
        out.has_av1 = true;
        out.video_track = track_num;
        if (pw > 0u) out.width = pw;
        if (ph > 0u) out.height = ph;
        if (default_duration_ns > 0u) {
            out.framerate = kNanosecondsPerSecond / static_cast<f64>(default_duration_ns);
        }
    } else if (codec_id == "A_OPUS") {
        out.has_opus = true;
        out.audio_track = track_num;
        out.audio_sample_rate = sample_rate;
        out.audio_channels = channels;
    }
}

void ParseTrackEntry(ByteSpan buf, WebmParsed& out) {
    u64 track_num = 0;
    Str codec_id;
    u32 pw = 0;
    u32 ph = 0;
    u64 default_duration_ns = 0;
    u32 sample_rate = kOpusSampleRateHz;
    u32 channels = 2;

    usize pos = 0;
    while (pos < buf.size()) {
        EbmlElem el{};
        if (!ReadEbmlElem(buf, pos, el)) break;
        const usize data_start = pos + el.header_len;
        const usize data_end = EbmlElemEnd(buf.size(), data_start, el);
        const ByteSpan payload = buf.subspan(data_start, data_end - data_start);

        if (el.id == kEbmlIdTrackNumber) {
            track_num = ReadEbmlUint(payload);
        } else if (el.id == kEbmlIdCodecId) {
            codec_id.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        } else if (el.id == kEbmlIdDefaultDuration) {
            default_duration_ns = ReadEbmlUint(payload);
        } else if (el.id == kEbmlIdVideo) {
            ParseVideoElement(payload, pw, ph);
        } else if (el.id == kEbmlIdAudio) {
            ParseAudioElement(payload, sample_rate, channels);
        }
        pos = data_end;
    }

    ApplyTrackEntry(codec_id, track_num, pw, ph, default_duration_ns, sample_rate, channels, out);
}

void CollectBlockPacket(ByteSpan root, usize block_off, usize block_len, WebmParsed& out) {
    if (block_len < kEbmlMinBlockBytes || block_off + block_len > root.size()) return;
    const ByteSpan blk = root.subspan(block_off, block_len);
    u64 track_num = 0;
    usize trk_len = 0;
    if (!ReadEbmlVint(blk, 0u, track_num, trk_len)) return;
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

void ParseTracksElement(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize tp = start;
    while (tp < end) {
        EbmlElem tel{};
        if (!ReadEbmlElem(data, tp, tel)) break;
        const usize ts = tp + tel.header_len;
        const usize te = EbmlElemEnd(end, ts, tel);
        if (tel.id == kEbmlIdTrackEntry) {
            ParseTrackEntry(data.subspan(ts, te - ts), out);
        }
        tp = te;
    }
}

void ParseBlockGroup(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize bp = start;
    while (bp < end) {
        EbmlElem bel{};
        if (!ReadEbmlElem(data, bp, bel)) break;
        const usize bs = bp + bel.header_len;
        const usize be = EbmlElemEnd(end, bs, bel);
        if (bel.id == kEbmlIdBlock) {
            CollectBlockPacket(data, bs, be - bs, out);
        }
        bp = be;
    }
}

void ParseClusterElement(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize cp = start;
    while (cp < end) {
        EbmlElem cel{};
        if (!ReadEbmlElem(data, cp, cel)) break;
        const usize cs = cp + cel.header_len;
        const usize ce = EbmlElemEnd(end, cs, cel);
        if (cel.id == kEbmlIdSimpleBlock) {
            CollectBlockPacket(data, cs, ce - cs, out);
        } else if (cel.id == kEbmlIdBlockGroup) {
            ParseBlockGroup(data, cs, ce, out);
        }
        cp = ce;
    }
}

} // namespace

bool ParseWebmContainer(ByteSpan data, WebmParsed& out) {
    if (data.size() < kEbmlMinContainerBytes) return false;
    EbmlElem ebml{};
    if (!ReadEbmlElem(data, 0u, ebml) || ebml.id != kEbmlIdHeader) return false;
    usize pos = ebml.header_len + static_cast<usize>(ebml.data_size);
    if (pos >= data.size()) return false;

    EbmlElem seg{};
    if (!ReadEbmlElem(data, pos, seg) || seg.id != kEbmlIdSegment) return false;
    pos += seg.header_len;
    const usize seg_end = EbmlElemEnd(data.size(), pos, seg);

    while (pos < seg_end) {
        EbmlElem el{};
        if (!ReadEbmlElem(data, pos, el)) break;
        const usize start = pos + el.header_len;
        const usize end = EbmlElemEnd(seg_end, start, el);
        if (el.id == kEbmlIdTracks) {
            ParseTracksElement(data, start, end, out);
        } else if (el.id == kEbmlIdCluster) {
            ParseClusterElement(data, start, end, out);
        }
        pos = end;
    }
    return out.has_av1;
}

} // namespace core::detail
