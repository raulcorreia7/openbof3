#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/source.hpp>

#include <memory>
#include <vector>

namespace core::internal {

inline constexpr f64 kDefaultWebmFramerate = 30.0;
inline constexpr u32 kOpusSampleRateHz = 48000u;
inline constexpr usize kWebmWindowBytes = usize{32} * 1024u;
inline constexpr usize kMaxWebmTracksBytes = usize{1} * kBytesPerMiB;
inline constexpr usize kMaxWebmVideoPacketBytes = usize{16} * kBytesPerMiB;
inline constexpr usize kMaxWebmAudioPacketBytes = usize{64} * 1024u;

// EBML / Matroska element IDs for WebM demuxing.
inline constexpr u32 kEbmlIdHeader = 0x1A45DFA3u;
inline constexpr u32 kEbmlIdSegment = 0x18538067u;
inline constexpr u32 kEbmlIdSeekHead = 0x114D9B74u;
inline constexpr u32 kEbmlIdInfo = 0x1549A966u;
inline constexpr u32 kEbmlIdTracks = 0x1654AE6Bu;
inline constexpr u32 kEbmlIdCluster = 0x1F43B675u;
inline constexpr u32 kEbmlIdCues = 0x1C53BB6Bu;
inline constexpr u32 kEbmlIdTags = 0x1254C367u;
inline constexpr u32 kEbmlIdChapters = 0x1043A770u;
inline constexpr u32 kEbmlIdAttachments = 0x1941A469u;
inline constexpr u32 kEbmlIdTrackEntry = 0xAEu;
inline constexpr u32 kEbmlIdTrackNumber = 0xD7u;
inline constexpr u32 kEbmlIdCodecId = 0x86u;
inline constexpr u32 kEbmlIdDefaultDuration = 0x23E383u;
inline constexpr u32 kEbmlIdVideo = 0xE0u;
inline constexpr u32 kEbmlIdPixelWidth = 0xB0u;
inline constexpr u32 kEbmlIdPixelHeight = 0xBAu;
inline constexpr u32 kEbmlIdAudio = 0xE1u;
inline constexpr u32 kEbmlIdSamplingFreq = 0xB5u;
inline constexpr u32 kEbmlIdChannels = 0x9Fu;
inline constexpr u32 kEbmlIdBlockGroup = 0xA0u;
inline constexpr u32 kEbmlIdBlock = 0xA1u;
inline constexpr u32 kEbmlIdSimpleBlock = 0xA3u;

struct WebmPacketSpan {
    u64 offset = 0u;
    usize size = 0u;
};

struct WebmStreamInfo {
    u32 width = 0u;
    u32 height = 0u;
    f64 framerate = kDefaultWebmFramerate;
    u64 video_track = 0u;
    u64 audio_track = 0u;
    u32 audio_sample_rate = kOpusSampleRateHz;
    u32 audio_channels = 2u;
    bool has_av1 = false;
    bool has_opus = false;
    u64 segment_end = 0u;
    u64 first_cluster_pos = 0u;
};

// Fixed-cap rolling read window over an immutable ByteSource so EBML header/cluster
// parsing never buffers the full container in RAM.
class BoundedSourceWindow {
public:
    explicit BoundedSourceWindow(std::shared_ptr<const io::ByteSource> source, usize cap = kWebmWindowBytes);

    [[nodiscard]] u64 Size() const noexcept { return m_source ? m_source->size() : 0u; }
    [[nodiscard]] usize Capacity() const noexcept { return m_buf.size(); }
    [[nodiscard]] bool ReadBytes(u64 offset, MutByteSpan dst);

private:
    std::shared_ptr<const io::ByteSource> m_source;
    std::vector<byte> m_buf;
    u64 m_win_offset = 0u;
    usize m_win_len = 0u;
};

// Independent streaming cluster/block cursor for a single track (video or audio).
// Skips non-matching track payloads without reading them and keeps memory strictly O(1).
class WebmTrackCursor {
public:
    WebmTrackCursor(std::shared_ptr<const io::ByteSource> source, u64 first_cluster_pos, u64 segment_end,
                    usize window_bytes = kWebmWindowBytes);

    [[nodiscard]] bool NextPacket(u64 target_track, WebmPacketSpan& out);

private:
    [[nodiscard]] bool TryExtractBlockPacket(u64 block_off, u64 block_len, u64 target_track, WebmPacketSpan& out);
    void StepBlockGroup(u64 target_track, WebmPacketSpan& out, bool& matched, bool& ok);
    void StepCluster(u64 target_track, WebmPacketSpan& out, bool& matched, bool& ok);
    [[nodiscard]] bool AdvanceToNextCluster(bool& ok);

    BoundedSourceWindow m_window;
    u64 m_segment_end = 0u;
    u64 m_segment_pos = 0u;
    bool m_in_cluster = false;
    bool m_cluster_unknown_size = false;
    u64 m_cluster_pos = 0u;
    u64 m_cluster_end = 0u;
    bool m_in_block_group = false;
    u64 m_bg_pos = 0u;
    u64 m_bg_end = 0u;
    bool m_eof = false;
};

[[nodiscard]] bool ParseWebmStreamHeader(const std::shared_ptr<const io::ByteSource>& source, WebmStreamInfo& out);

} // namespace core::internal
