#pragma once

#include <engine/base/types.hpp>

#include <vector>

namespace core::detail {

inline constexpr f64 kDefaultWebmFramerate = 30.0;
inline constexpr u32 kOpusSampleRateHz = 48000u;

// EBML / Matroska element IDs for WebM demuxing.
inline constexpr u32 kEbmlIdHeader = 0x1A45DFA3u;
inline constexpr u32 kEbmlIdSegment = 0x18538067u;
inline constexpr u32 kEbmlIdTracks = 0x1654AE6Bu;
inline constexpr u32 kEbmlIdCluster = 0x1F43B675u;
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

struct WebmPacket {
    usize offset = 0;
    usize size = 0;
};

struct WebmParsed {
    u32 width = 0;
    u32 height = 0;
    f64 framerate = kDefaultWebmFramerate;
    u64 video_track = 0;
    u64 audio_track = 0;
    u32 audio_sample_rate = kOpusSampleRateHz;
    u32 audio_channels = 2;
    bool has_av1 = false;
    bool has_opus = false;
    std::vector<WebmPacket> video_packets;
    std::vector<WebmPacket> audio_packets;
};

[[nodiscard]] bool ParseWebmContainer(ByteSpan data, WebmParsed& out);

} // namespace core::detail
