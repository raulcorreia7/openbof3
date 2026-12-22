#pragma once

#include <bof3/types.hpp>
#include <openbof/sdk/game_api.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "sys/dialogue/dialogue_preview.hpp"

namespace bof3 {

// The host owns the display buffer. A presentation can follow many ticks or repeat while paused.
struct CampaignDisplay {
    sim::HostBridge& host;
    DialoguePreview* preview{};
    f32 aspect{};
    sim::EventSubscription on_render;

    CampaignDisplay(sim::HostBridge& bridge, sim::EventBus& events, DialoguePreview* dialogue);

    static u8* Acquire(void* context, u32 width, u32 height, f32 ratio) noexcept;
    void Extract(const sim::RenderExtractEvent&);
};

} // namespace bof3
