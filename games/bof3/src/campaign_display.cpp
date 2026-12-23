#include "campaign_display.hpp"

#include <bof3/content.hpp>
#include <bof3/session.hpp>

#include <algorithm>
#include <cmath>
#include <new>

namespace bof3 {

CampaignDisplay::CampaignDisplay(sim::HostBridge& bridge, sim::EventBus& events, DialoguePreview* dialogue)
    : host(bridge), preview(dialogue),
      on_render(events.Connect<sim::RenderExtractEvent, &CampaignDisplay::Extract>(*this)) {}

u8* CampaignDisplay::Acquire(void* context, u32 width, u32 height, f32 ratio) noexcept {
    if (!width || !height || !std::isfinite(ratio) || ratio <= 0.f) return nullptr;
    auto& self = *static_cast<CampaignDisplay*>(context);
    auto& images = self.host.frame.images;
    try {
        images.resize(1);
        auto& image = images.front();
        constexpr usize kRgbaBytesPerPixel = 4u;
        if (image.rgba.max_size() / kRgbaBytesPerPixel / width < height) return nullptr;
        image.rgba.resize(static_cast<usize>(width) * height * kRgbaBytesPerPixel);
        image.view = {};
        image.width = width;
        image.height = height;
        self.aspect = ratio;
        return reinterpret_cast<u8*>(image.rgba.data());
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
}

void CampaignDisplay::Extract(const sim::RenderExtractEvent&) {
    if (!host.width || !host.height || host.request_quit) return;
    auto& frame = host.frame;
    // The provider owns the framed image. Overlays (dialogue and mod UI) are
    // rebuilt for every extraction so repeated presents do not accumulate.
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    if (frame.images.size() > 1u) frame.images.resize(1u);
    const auto& session = *static_cast<const Session*>(host.content.data.get());
    if (!session.present(session.instance, this, Acquire)) {
        frame.status_banner = "Game display unavailable";
        host.request_quit = true;
        return;
    }
    // A window can resize while the simulation and pixel buffer stay still.
    if (aspect <= 0.f || frame.images.empty()) return;
    auto& image = frame.images.front();
    const auto width = static_cast<f32>(host.width);
    const auto height = static_cast<f32>(host.height);
    image.w = std::min(1.0f, std::round(height * aspect) / width);
    image.h = std::min(1.0f, std::round(width / aspect) / height);
    image.x = (1.f - image.w) * .5f;
    image.y = (1.f - image.h) * .5f;
    if (preview && preview->Presenting()) {
        const auto& content = GetGameContent(host);
        preview->Render(frame, core::Span<const sim::RenderImage>(content.art.data(), content.art.size()), aspect);
    }
}

} // namespace bof3
