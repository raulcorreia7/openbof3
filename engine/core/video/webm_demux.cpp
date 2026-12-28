#include <engine/core/strings.hpp>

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
    if (len > kEbmlMaxIdBytes || len > data.size() - pos) return false;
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
    if (len > kEbmlMaxVintBytes || len > data.size() - pos) return false;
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

bool IsMasterElement(u32 id) noexcept {
    return id == kEbmlIdSegment || id == kEbmlIdTracks || id == kEbmlIdCluster || id == kEbmlIdTrackEntry ||
           id == kEbmlIdVideo || id == kEbmlIdAudio || id == kEbmlIdBlockGroup;
}

// Reads an EBML element strictly within [pos, limit), rejecting any size that overflows usize
// or extends past the enclosing wire-byte boundary.
bool ReadBoundedEbmlElem(ByteSpan data, usize pos, usize limit, EbmlElem& out, usize& out_start,
                         usize& out_end) noexcept {
    if (limit > data.size() || pos >= limit) return false;
    if (!ReadEbmlElem(data.first(limit), pos, out)) return false;
    if (out.header_len > limit - pos) return false;
    const usize data_start = pos + out.header_len;
    const usize remaining = limit - data_start;
    if (out.unknown_size) {
        if (!IsMasterElement(out.id)) return false;
        out_start = data_start;
        out_end = limit;
        return true;
    }
    if (out.data_size > static_cast<u64>(remaining)) return false;
    out_start = data_start;
    out_end = data_start + static_cast<usize>(out.data_size);
    return true;
}

u64 ReadEbmlUint(ByteSpan payload) noexcept {
    if (payload.size() > sizeof(u64)) return 0u;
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

bool ParseVideoElement(ByteSpan payload, u32& pw, u32& ph) noexcept {
    usize vp = 0;
    while (vp < payload.size()) {
        EbmlElem vel{};
        usize vs = 0;
        usize ve = 0;
        if (!ReadBoundedEbmlElem(payload, vp, payload.size(), vel, vs, ve)) return false;
        const ByteSpan vpl = payload.subspan(vs, ve - vs);
        if (vel.id == kEbmlIdPixelWidth) pw = static_cast<u32>(ReadEbmlUint(vpl));
        if (vel.id == kEbmlIdPixelHeight) ph = static_cast<u32>(ReadEbmlUint(vpl));
        vp = ve;
    }
    return true;
}

bool ParseAudioElement(ByteSpan payload, u32& sample_rate, u32& channels) noexcept {
    usize ap = 0;
    while (ap < payload.size()) {
        EbmlElem ael{};
        usize as = 0;
        usize ae = 0;
        if (!ReadBoundedEbmlElem(payload, ap, payload.size(), ael, as, ae)) return false;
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
    return true;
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

bool ParseTrackEntry(ByteSpan buf, WebmParsed& out) {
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
        usize data_start = 0;
        usize data_end = 0;
        if (!ReadBoundedEbmlElem(buf, pos, buf.size(), el, data_start, data_end)) return false;
        const ByteSpan payload = buf.subspan(data_start, data_end - data_start);

        if (el.id == kEbmlIdTrackNumber) {
            track_num = ReadEbmlUint(payload);
        } else if (el.id == kEbmlIdCodecId) {
            codec_id.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        } else if (el.id == kEbmlIdDefaultDuration) {
            default_duration_ns = ReadEbmlUint(payload);
        } else if (el.id == kEbmlIdVideo) {
            if (!ParseVideoElement(payload, pw, ph)) return false;
        } else if (el.id == kEbmlIdAudio) {
            if (!ParseAudioElement(payload, sample_rate, channels)) return false;
        }
        pos = data_end;
    }

    ApplyTrackEntry(codec_id, track_num, pw, ph, default_duration_ns, sample_rate, channels, out);
    return true;
}

void CollectBlockPacket(ByteSpan root, usize block_off, usize block_len, WebmParsed& out) {
    if (block_off > root.size() || block_len < kEbmlMinBlockBytes || block_len > root.size() - block_off) return;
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

bool ParseTracksElement(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize tp = start;
    while (tp < end) {
        EbmlElem tel{};
        usize ts = 0;
        usize te = 0;
        if (!ReadBoundedEbmlElem(data, tp, end, tel, ts, te)) return false;
        if (tel.id == kEbmlIdTrackEntry) {
            if (!ParseTrackEntry(data.subspan(ts, te - ts), out)) return false;
        }
        tp = te;
    }
    return true;
}

bool ParseBlockGroup(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize bp = start;
    while (bp < end) {
        EbmlElem bel{};
        usize bs = 0;
        usize be = 0;
        if (!ReadBoundedEbmlElem(data, bp, end, bel, bs, be)) return false;
        if (bel.id == kEbmlIdBlock) {
            CollectBlockPacket(data, bs, be - bs, out);
        }
        bp = be;
    }
    return true;
}

bool ParseClusterElement(ByteSpan data, usize start, usize end, WebmParsed& out) {
    usize cp = start;
    while (cp < end) {
        EbmlElem cel{};
        usize cs = 0;
        usize ce = 0;
        if (!ReadBoundedEbmlElem(data, cp, end, cel, cs, ce)) return false;
        if (cel.id == kEbmlIdSimpleBlock) {
            CollectBlockPacket(data, cs, ce - cs, out);
        } else if (cel.id == kEbmlIdBlockGroup) {
            if (!ParseBlockGroup(data, cs, ce, out)) return false;
        }
        cp = ce;
    }
    return true;
}

} // namespace

bool ParseWebmContainer(ByteSpan data, WebmParsed& out) {
    if (data.size() < kEbmlMinContainerBytes) return false;
    EbmlElem ebml{};
    usize ebml_start = 0;
    usize ebml_end = 0;
    if (!ReadBoundedEbmlElem(data, 0u, data.size(), ebml, ebml_start, ebml_end) || ebml.id != kEbmlIdHeader) {
        return false;
    }
    usize pos = ebml_end;
    if (pos >= data.size()) return false;

    EbmlElem seg{};
    usize seg_start = 0;
    usize seg_end = 0;
    if (!ReadBoundedEbmlElem(data, pos, data.size(), seg, seg_start, seg_end) || seg.id != kEbmlIdSegment) {
        return false;
    }
    pos = seg_start;

    while (pos < seg_end) {
        EbmlElem el{};
        usize start = 0;
        usize end = 0;
        if (!ReadBoundedEbmlElem(data, pos, seg_end, el, start, end)) return false;
        if (el.id == kEbmlIdTracks) {
            if (!ParseTracksElement(data, start, end, out)) return false;
        } else if (el.id == kEbmlIdCluster) {
            if (!ParseClusterElement(data, start, end, out)) return false;
        }
        pos = end;
    }
    return out.has_av1;
}

} // namespace core::detail
