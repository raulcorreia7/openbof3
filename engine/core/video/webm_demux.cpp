#include <engine/core/checked.hpp>
#include <engine/core/strings.hpp>

#include "webm_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <utility>

namespace core::internal {

namespace {

struct EbmlElem {
    u32 id = 0u;
    usize header_len = 0u;
    u64 data_size = 0u;
    bool unknown_size = false;
};

constexpr u8 kEbmlVintMarkerInit = 0x80u;
constexpr u64 kEbmlByteMask = 0xFFu;
constexpr usize kEbmlMaxIdBytes = 4u;
constexpr usize kEbmlMaxVintBytes = 8u;
constexpr usize kEbmlMaxElemHeaderBytes = kEbmlMaxIdBytes + kEbmlMaxVintBytes;
constexpr usize kEbmlMaxBlockHeaderBytes = kEbmlMaxVintBytes + 3u;
constexpr usize kEbmlMinBlockBytes = 4u;
constexpr u64 kEbmlMinContainerBytes = 16u;
constexpr f64 kNanosecondsPerSecond = 1e9;

constexpr std::array<u32, 7u> kMasterElementIds{
    kEbmlIdSegment, kEbmlIdTracks, kEbmlIdCluster, kEbmlIdTrackEntry, kEbmlIdVideo, kEbmlIdAudio, kEbmlIdBlockGroup,
};
constexpr std::array<u32, 10u> kSegmentTopLevelIds{
    kEbmlIdCluster, kEbmlIdTracks,   kEbmlIdCues,        kEbmlIdInfo,   kEbmlIdSeekHead,
    kEbmlIdTags,    kEbmlIdChapters, kEbmlIdAttachments, kEbmlIdHeader, kEbmlIdSegment,
};

[[nodiscard]] bool ContainsId(Span<const u32> ids, u32 id) noexcept {
    return std::ranges::find(ids, id) != ids.end();
}

// Unified EBML variable-length integer reader (mask_marker=false for element IDs, true for VINT sizes/values).
[[nodiscard]] bool ReadEbmlVarint(ByteSpan data, usize pos, usize max_bytes, bool mask_marker, u64& out_val,
                                  usize& out_len, bool* is_unknown = nullptr) noexcept {
    if (pos >= data.size()) return false;
    const u8 first = static_cast<u8>(data[pos]);
    if (first == 0u) return false;
    usize len = 1u;
    u8 mask = kEbmlVintMarkerInit;
    while (len <= max_bytes && (first & mask) == 0u) {
        mask >>= 1u;
        ++len;
    }
    if (len > max_bytes || len > data.size() - pos) return false;

    u64 val = mask_marker ? static_cast<u64>(first & static_cast<u8>(mask - 1u)) : static_cast<u64>(first);
    u64 all_ones = static_cast<u64>(mask - 1u);
    for (usize i = 1u; i < len; ++i) {
        val = (val << kBitsPerByte) | static_cast<u8>(data[pos + i]);
        all_ones = (all_ones << kBitsPerByte) | kEbmlByteMask;
    }
    if (is_unknown != nullptr) *is_unknown = (val == all_ones);
    out_val = val;
    out_len = len;
    return true;
}

[[nodiscard]] bool ReadEbmlElemHeader(ByteSpan data, usize pos, EbmlElem& out) noexcept {
    u64 raw_id = 0u;
    usize id_len = 0u;
    usize sz_len = 0u;
    if (!ReadEbmlVarint(data, pos, kEbmlMaxIdBytes, false, raw_id, id_len)) return false;
    if (!ReadEbmlVarint(data, pos + id_len, kEbmlMaxVintBytes, true, out.data_size, sz_len, &out.unknown_size)) {
        return false;
    }
    out.id = static_cast<u32>(raw_id);
    out.header_len = id_len + sz_len;
    return true;
}

template <typename OffsetT>
[[nodiscard]] bool FinalizeElemBounds(OffsetT pos, OffsetT limit, const EbmlElem& el, OffsetT& out_start,
                                      OffsetT& out_end) noexcept {
    const auto hdr = static_cast<OffsetT>(el.header_len);
    if (hdr > limit - pos) return false;
    const OffsetT data_start = pos + hdr;
    const OffsetT remaining = limit - data_start;
    if (el.unknown_size) {
        if (!ContainsId(kMasterElementIds, el.id)) return false;
        out_start = data_start;
        out_end = limit;
        return true;
    }
    if (el.data_size > static_cast<u64>(remaining)) return false;
    out_start = data_start;
    out_end = data_start + static_cast<OffsetT>(el.data_size);
    return true;
}

[[nodiscard]] bool ReadWindowEbmlElem(BoundedSourceWindow& win, u64 pos, u64 limit, EbmlElem& out, u64& out_start,
                                      u64& out_end) {
    if (limit > win.Size() || pos >= limit) return false;
    const usize avail = static_cast<usize>(std::min<u64>(limit - pos, static_cast<u64>(kEbmlMaxElemHeaderBytes)));
    std::array<byte, kEbmlMaxElemHeaderBytes> hdr{};
    if (!win.ReadBytes(pos, MutByteSpan{hdr.data(), avail})) return false;
    if (!ReadEbmlElemHeader(ByteSpan{hdr.data(), avail}, 0u, out)) return false;
    return FinalizeElemBounds(pos, limit, out, out_start, out_end);
}

[[nodiscard]] bool PeekWindowEbmlId(BoundedSourceWindow& win, u64 pos, u64 limit, u32& out_id) {
    if (limit > win.Size() || pos >= limit) return false;
    const usize avail = static_cast<usize>(std::min<u64>(limit - pos, static_cast<u64>(kEbmlMaxIdBytes)));
    std::array<byte, kEbmlMaxIdBytes> hdr{};
    if (!win.ReadBytes(pos, MutByteSpan{hdr.data(), avail})) return false;
    u64 raw_id = 0u;
    usize len = 0u;
    if (!ReadEbmlVarint(ByteSpan{hdr.data(), avail}, 0u, kEbmlMaxIdBytes, false, raw_id, len)) return false;
    out_id = static_cast<u32>(raw_id);
    return true;
}

template <typename Fn> [[nodiscard]] bool ForEachMemElem(ByteSpan data, Fn&& fn) {
    usize pos = 0u;
    while (pos < data.size()) {
        EbmlElem el{};
        usize start = 0u;
        usize end = 0u;
        if (!ReadEbmlElemHeader(data, pos, el) || !FinalizeElemBounds(pos, data.size(), el, start, end)) return false;
        if (!fn(el.id, data.subspan(start, end - start))) return false;
        pos = end;
    }
    return true;
}

[[nodiscard]] u64 ReadEbmlUint(ByteSpan payload) noexcept {
    if (payload.size() > sizeof(u64)) return 0u;
    u64 v = 0u;
    for (const byte b : payload) v = (v << kBitsPerByte) | static_cast<u8>(b);
    return v;
}

[[nodiscard]] f64 ReadEbmlFloat(ByteSpan payload) noexcept {
    if (payload.size() == sizeof(f32)) {
        const u32 bits = static_cast<u32>(ReadEbmlUint(payload));
        f32 f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        return static_cast<f64>(f);
    }
    if (payload.size() == sizeof(f64)) {
        const u64 bits = ReadEbmlUint(payload);
        f64 d = 0.0;
        std::memcpy(&d, &bits, sizeof(d));
        return d;
    }
    return 0.0;
}

[[nodiscard]] bool ParseVideoTrack(ByteSpan payload, u32& pw, u32& ph) {
    return ForEachMemElem(payload, [&](u32 vid, ByteSpan vpl) {
        if (vid == kEbmlIdPixelWidth) pw = static_cast<u32>(ReadEbmlUint(vpl));
        if (vid == kEbmlIdPixelHeight) ph = static_cast<u32>(ReadEbmlUint(vpl));
        return true;
    });
}

[[nodiscard]] bool ParseAudioTrack(ByteSpan payload, u32& sample_rate, u32& channels) {
    return ForEachMemElem(payload, [&](u32 aid, ByteSpan apl) {
        if (aid == kEbmlIdSamplingFreq) {
            if (const f64 sr = ReadEbmlFloat(apl); sr > 0.0) sample_rate = static_cast<u32>(sr);
        } else if (aid == kEbmlIdChannels) {
            if (const u64 ch = ReadEbmlUint(apl); ch >= 1u && ch <= 2u) channels = static_cast<u32>(ch);
        }
        return true;
    });
}

[[nodiscard]] bool ParseTrackEntry(ByteSpan buf, WebmStreamInfo& out) {
    u64 track_num = 0u;
    Str codec_id;
    u32 pw = 0u;
    u32 ph = 0u;
    u64 default_duration_ns = 0u;
    u32 sample_rate = kOpusSampleRateHz;
    u32 channels = 2u;

    const bool ok = ForEachMemElem(buf, [&](u32 id, ByteSpan payload) {
        if (id == kEbmlIdTrackNumber)
            track_num = ReadEbmlUint(payload);
        else if (id == kEbmlIdCodecId)
            codec_id.assign(reinterpret_cast<const char*>(payload.data()), payload.size());
        else if (id == kEbmlIdDefaultDuration)
            default_duration_ns = ReadEbmlUint(payload);
        else if (id == kEbmlIdVideo)
            return ParseVideoTrack(payload, pw, ph);
        else if (id == kEbmlIdAudio)
            return ParseAudioTrack(payload, sample_rate, channels);
        return true;
    });
    if (!ok) return false;
    if (track_num == 0u) return true;

    if (codec_id == "V_AV1") {
        out.has_av1 = true;
        out.video_track = track_num;
        if (pw > 0u) out.width = pw;
        if (ph > 0u) out.height = ph;
        if (default_duration_ns > 0u) out.framerate = kNanosecondsPerSecond / static_cast<f64>(default_duration_ns);
    } else if (codec_id == "A_OPUS") {
        out.has_opus = true;
        out.audio_track = track_num;
        out.audio_sample_rate = sample_rate;
        out.audio_channels = channels;
    }
    return true;
}

[[nodiscard]] bool ValidateFirstClusterElement(BoundedSourceWindow& win, u64 start, u64 end, bool unknown_size) {
    if (start >= end) return true;
    if (unknown_size) {
        u32 peek_id = 0u;
        if (!PeekWindowEbmlId(win, start, end, peek_id)) return false;
        if (ContainsId(kSegmentTopLevelIds, peek_id)) return true;
    }
    EbmlElem cel{};
    u64 cs = 0u;
    u64 ce = 0u;
    return ReadWindowEbmlElem(win, start, end, cel, cs, ce);
}

} // namespace

BoundedSourceWindow::BoundedSourceWindow(std::shared_ptr<const io::ByteSource> source, usize cap)
    : m_source(std::move(source)), m_buf(std::max<usize>(cap, kEbmlMaxElemHeaderBytes)) {}

bool BoundedSourceWindow::ReadBytes(u64 offset, MutByteSpan dst) {
    if (!m_source) return false;
    if (dst.empty()) return true;
    const auto end = CheckedAdd(offset, static_cast<u64>(dst.size()));
    if (!end || *end > m_source->size()) return false;

    if (m_win_len > 0u && offset >= m_win_offset && *end <= m_win_offset + static_cast<u64>(m_win_len)) {
        std::memcpy(dst.data(), m_buf.data() + static_cast<usize>(offset - m_win_offset), dst.size());
        return true;
    }
    if (dst.size() > m_buf.size()) return io::ReadExact(*m_source, offset, dst).has_value();

    const usize refill = static_cast<usize>(std::min<u64>(static_cast<u64>(m_buf.size()), m_source->size() - offset));
    const auto got = m_source->ReadAt(offset, MutByteSpan{m_buf.data(), refill});
    if (!got || *got < dst.size()) {
        m_win_len = 0u;
        return false;
    }
    m_win_offset = offset;
    m_win_len = *got;
    std::memcpy(dst.data(), m_buf.data(), dst.size());
    return true;
}

WebmTrackCursor::WebmTrackCursor(std::shared_ptr<const io::ByteSource> source, u64 first_cluster_pos, u64 segment_end,
                                 usize window_bytes)
    : m_window(std::move(source), window_bytes), m_segment_end(segment_end), m_segment_pos(first_cluster_pos) {}

bool WebmTrackCursor::TryExtractBlockPacket(u64 block_off, u64 block_len, u64 target_track, WebmPacketSpan& out) {
    if (block_len < static_cast<u64>(kEbmlMinBlockBytes)) return false;
    const usize hdr_read = static_cast<usize>(std::min<u64>(block_len, static_cast<u64>(kEbmlMaxBlockHeaderBytes)));
    std::array<byte, kEbmlMaxBlockHeaderBytes> hdr{};
    if (!m_window.ReadBytes(block_off, MutByteSpan{hdr.data(), hdr_read})) return false;

    u64 track_num = 0u;
    usize trk_len = 0u;
    if (!ReadEbmlVarint(ByteSpan{hdr.data(), hdr_read}, 0u, kEbmlMaxVintBytes, true, track_num, trk_len)) return false;
    const usize header_sz = trk_len + 3u; // track vint + int16 timecode + flags byte
    if (header_sz > hdr_read || static_cast<u64>(header_sz) >= block_len) return false;
    const u8 lacing = static_cast<u8>((static_cast<u8>(hdr[trk_len + 2u]) >> 1u) & 0x03u);
    if (lacing != 0u || track_num != target_track) return false;

    const u64 payload_len = block_len - static_cast<u64>(header_sz);
    if (payload_len > static_cast<u64>(std::numeric_limits<usize>::max())) return false;
    out = WebmPacketSpan{block_off + static_cast<u64>(header_sz), static_cast<usize>(payload_len)};
    return true;
}

void WebmTrackCursor::StepBlockGroup(u64 target_track, WebmPacketSpan& out, bool& matched, bool& ok) {
    while (m_bg_pos < m_bg_end) {
        EbmlElem bel{};
        u64 bs = 0u;
        u64 be = 0u;
        if (!ReadWindowEbmlElem(m_window, m_bg_pos, m_bg_end, bel, bs, be)) {
            ok = false;
            return;
        }
        m_bg_pos = be;
        if (bel.id == kEbmlIdBlock && TryExtractBlockPacket(bs, be - bs, target_track, out)) {
            matched = true;
            return;
        }
    }
    m_in_block_group = false;
}

void WebmTrackCursor::StepCluster(u64 target_track, WebmPacketSpan& out, bool& matched, bool& ok) {
    while (m_cluster_pos < m_cluster_end) {
        if (m_cluster_unknown_size) {
            u32 peek_id = 0u;
            if (!PeekWindowEbmlId(m_window, m_cluster_pos, m_cluster_end, peek_id)) {
                ok = false;
                return;
            }
            if (ContainsId(kSegmentTopLevelIds, peek_id)) {
                m_segment_pos = m_cluster_pos;
                m_in_cluster = false;
                return;
            }
        }
        EbmlElem cel{};
        u64 cs = 0u;
        u64 ce = 0u;
        if (!ReadWindowEbmlElem(m_window, m_cluster_pos, m_cluster_end, cel, cs, ce)) {
            ok = false;
            return;
        }
        m_cluster_pos = ce;
        if (cel.id == kEbmlIdSimpleBlock) {
            if (TryExtractBlockPacket(cs, ce - cs, target_track, out)) {
                matched = true;
                return;
            }
        } else if (cel.id == kEbmlIdBlockGroup) {
            m_in_block_group = true;
            m_bg_pos = cs;
            m_bg_end = ce;
            StepBlockGroup(target_track, out, matched, ok);
            if (!ok || matched) return;
        }
    }
    m_in_cluster = false;
}

bool WebmTrackCursor::AdvanceToNextCluster(bool& ok) {
    while (m_segment_pos < m_segment_end) {
        EbmlElem el{};
        u64 start = 0u;
        u64 end = 0u;
        if (!ReadWindowEbmlElem(m_window, m_segment_pos, m_segment_end, el, start, end)) {
            ok = false;
            return false;
        }
        m_segment_pos = end;
        if (el.id == kEbmlIdCluster) {
            m_in_cluster = true;
            m_cluster_unknown_size = el.unknown_size;
            m_cluster_pos = start;
            m_cluster_end = end;
            return true;
        }
    }
    return false;
}

bool WebmTrackCursor::NextPacket(u64 target_track, WebmPacketSpan& out) {
    if (m_eof || target_track == 0u) return false;
    while (true) {
        bool matched = false;
        bool ok = true;
        if (m_in_block_group) StepBlockGroup(target_track, out, matched, ok);
        if (ok && !matched && m_in_cluster) StepCluster(target_track, out, matched, ok);
        if (!ok) {
            m_eof = true;
            return false;
        }
        if (matched) return true;
        if (!AdvanceToNextCluster(ok)) {
            m_eof = true;
            return false;
        }
    }
}

bool ParseWebmStreamHeader(const std::shared_ptr<const io::ByteSource>& source, WebmStreamInfo& out) {
    if (!source || source->size() < kEbmlMinContainerBytes) return false;
    BoundedSourceWindow win(source, kWebmWindowBytes);
    const u64 file_size = win.Size();

    EbmlElem ebml{};
    EbmlElem seg{};
    u64 ebml_start = 0u;
    u64 ebml_end = 0u;
    u64 seg_start = 0u;
    u64 seg_end = 0u;
    if (!ReadWindowEbmlElem(win, 0u, file_size, ebml, ebml_start, ebml_end) || ebml.id != kEbmlIdHeader ||
        ebml_end >= file_size) {
        return false;
    }
    if (!ReadWindowEbmlElem(win, ebml_end, file_size, seg, seg_start, seg_end) || seg.id != kEbmlIdSegment) {
        return false;
    }

    out.segment_end = seg_end;
    out.first_cluster_pos = seg_end;

    u64 pos = seg_start;
    while (pos < seg_end) {
        EbmlElem el{};
        u64 start = 0u;
        u64 end = 0u;
        if (!ReadWindowEbmlElem(win, pos, seg_end, el, start, end)) return false;
        if (el.id == kEbmlIdTracks) {
            const u64 tracks_len = end - start;
            if (tracks_len > static_cast<u64>(kMaxWebmTracksBytes)) return false;
            std::vector<byte> tracks_buf(static_cast<usize>(tracks_len));
            if (!tracks_buf.empty() && !win.ReadBytes(start, MutByteSpan{tracks_buf})) return false;
            const bool parsed = ForEachMemElem(ByteSpan{tracks_buf}, [&](u32 tid, ByteSpan tpl) {
                return tid != kEbmlIdTrackEntry || ParseTrackEntry(tpl, out);
            });
            if (!parsed) return false;
        } else if (el.id == kEbmlIdCluster) {
            out.first_cluster_pos = pos;
            if (!ValidateFirstClusterElement(win, start, end, el.unknown_size)) return false;
            break;
        }
        pos = end;
    }
    return out.has_av1;
}

} // namespace core::internal
