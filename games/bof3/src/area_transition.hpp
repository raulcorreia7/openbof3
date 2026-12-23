#pragma once

#include <bof3/content.hpp>
#include <bof3/field_story.hpp>
#include <engine/sim/world.hpp>
#include <openbof/sdk/host_bridge.hpp>

#include "camera/camera.hpp"
#include "runtime_state.hpp"
#include "sys/fade.hpp"

namespace bof3 {

enum class LoadingPhase : u8 {
    Idle = 0,
    Preparing,
    Spawning,
    Ready,
};

enum class AreaLoadResult : u8 {
    Loading = 0,
    Complete,
};

struct AreaLoadContext {
    sim::SimWorld& world;
    const GameContent& content;
    RuntimeSessionState& session;
    const RuntimeFeatureFlags& features;
    FieldStory& story;
    FieldCamera& camera;
    FadeState& fade;
    u32& area_index;
    u32& scene_id;
    u32& scene_step;
};

// Orchestrates data-driven area transitions, unbounded numeric/named area IDs,
// portal/spawn lookup, DomainRegistry hooks, and EnTT trigger spawning.
class AreaTransitionController {
public:
    [[nodiscard]] static Str FormatNumericAreaId(u32 area_num);
    [[nodiscard]] static Opt<u32> ParseAnyAreaNumber(StrView area_id) noexcept;
    [[nodiscard]] static Opt<u32> TryFindAreaIndex(const GameContent& content, StrView area_id) noexcept;
    [[nodiscard]] static u32 FindAreaIndex(const GameContent& content, StrView area_id) noexcept;
    [[nodiscard]] static const FieldMap* ResolveArea(const GameContent& content, u32 area_index) noexcept;
    [[nodiscard]] static const Placement* FindPortal(const FieldMap& area, const FieldStory& story,
                                                     StrView target_area_id) noexcept;
    [[nodiscard]] static const Placement* FindPortalAt(const FieldMap& area, const FieldStory& story, Vec2 pos,
                                                       f32 radius) noexcept;
    [[nodiscard]] static Vec2 ResolveSpawnPosition(const FieldMap* area, Vec2 requested_pos) noexcept;

    void BeginLoad(const GameContent& content, const AreaLoadRequest& request);
    void ExecuteLoadNow(const AreaLoadRequest& request, AreaLoadContext& ctx);
    [[nodiscard]] AreaLoadResult Tick(AreaLoadContext& ctx);
    void Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art, f32 ratio) const;

    [[nodiscard]] LoadingPhase Phase() const noexcept { return m_phase; }
    [[nodiscard]] u32 SpawnedTriggerCount() const noexcept { return m_spawned_triggers; }
    [[nodiscard]] u32 LoadingTicksRemaining() const noexcept { return m_ticks_remaining; }
    [[nodiscard]] u32 TotalLoadingTicks() const noexcept { return m_total_loading_ticks; }
    [[nodiscard]] f32 LoadingProgress() const noexcept;
    [[nodiscard]] const Str& TargetAreaId() const noexcept { return m_request.area_id; }

private:
    LoadingPhase m_phase = LoadingPhase::Idle;
    AreaLoadRequest m_request{};
    u32 m_ticks_remaining = 0u;
    u32 m_total_loading_ticks = 0u;
    u32 m_spawned_triggers = 0u;
};

} // namespace bof3
