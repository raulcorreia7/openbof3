#pragma once

#include <engine/client/feedback_world.hpp>
#include <engine/client/nextgen_pipeline.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/memory/memory_context.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/vfs/dev_overlay.hpp>

#include <memory>
#include <vector>

namespace client {

struct ClientCoreServices {
    core::memory::MemoryContext memory{};
    core::JobSystem jobs{0u};
    io::AsyncVFS vfs{jobs};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{0xB0F3'0001ULL};
    io::Vfs dev_vfs{};
    io::DevOverlay vfs_dev_overlay{};
};

struct ClientCleanRoomServices {
    VisualRegistry visuals{};
    FeedbackWorld feedback{};
    NextGenPipeline nextgen{};
    NotificationCenter notifications{};
    std::shared_ptr<NativeOverlayBackend> overlay_ui{};
    std::shared_ptr<RmlUiBackend> rml_ui{};
    std::shared_ptr<IUIBackend> ui_backend{};
    std::vector<core::Str> mounted_screens{};
    core::VirtualArena ui_arena{};
    core::usize lent_ui_quads = 0u;
    core::usize lent_ui_labels = 0u;
};

} // namespace client
