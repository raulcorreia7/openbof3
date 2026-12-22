#pragma once

#include <engine/base/types.hpp>

#include <vector>

namespace core::detail {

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

[[nodiscard]] bool parse_webm_container(ByteSpan data, WebmParsed& out);

} // namespace core::detail
