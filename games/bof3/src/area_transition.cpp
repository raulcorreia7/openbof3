#include "area_transition.hpp"

#include <bof3/field_triggers.hpp>
#include <bof3/map_geometry.hpp>
#include <bof3/systems/battle.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <bof3/systems/stats.hpp>

#include "ui/canvas.hpp"

#include <algorithm>
#include <utility>

namespace bof3 {
namespace {

constexpr f32 kLoadPanelX = 64.0f;
constexpr f32 kLoadPanelY = 92.0f;
constexpr f32 kLoadPanelW = 192.0f;
constexpr f32 kLoadPanelH = 52.0f;
constexpr f32 kLoadTitleX = 82.0f;
constexpr f32 kLoadTitleY = 104.0f;
constexpr f32 kLoadBarX = 82.0f;
constexpr f32 kLoadBarY = 124.0f;
constexpr f32 kLoadBarW = 156.0f;
constexpr f32 kLoadBarH = 8.0f;
constexpr f32 kLoadTextHeight = 10.0f;
constexpr f32 kLoadPhasePreparingFill = 0.35f;
constexpr f32 kLoadPhaseSpawningFill = 0.7f;
constexpr Vec4 kLoadBarColor{0.35f, 0.78f, 0.95f, 1.0f};
constexpr Vec4 kLoadTextColor{0.96f, 0.95f, 0.88f, 1.0f};
constexpr f64 kDefaultStartingWillpower = 10.0;
constexpr core::StrID kHerbItemId{"item.herb"};

void PopulateDomainRegistryFromContent(systems::DomainRegistry& registry, const GameContent& content) {
    for (const FieldMap& area : content.areas) {
        if (registry.FindArea(area.area_id) != nullptr) continue;
        systems::AreaEntry entry{};
        entry.id = systems::AreaId{area.area_id};
        entry.key = area.area_id;
        entry.display_name = area.display_name.empty() ? area.area_id : area.display_name;
        entry.safe_zone = area.units.empty() && area.formations.empty();
        registry.RegisterArea(std::move(entry));
    }
    if (registry.FindArea(kDefaultStartAreaId) == nullptr) {
        systems::AreaEntry fallback{};
        fallback.id = systems::AreaId{kDefaultStartAreaId};
        fallback.key = Str(kDefaultStartAreaId);
        fallback.display_name = "Dauna Mine";
        fallback.safe_zone = false;
        registry.RegisterArea(std::move(fallback));
    }
}

void ResetCameraForArea(FieldCamera& camera, const FieldMap* area, Vec2 spawn_pos) {
    camera = FieldCamera{};
    const f32 ground_y =
        area != nullptr ? SampleTerrainHeight(area->width, area->height, area->corner_heights, spawn_pos) : 0.0f;
    camera.target = {spawn_pos.x, ground_y, spawn_pos.y};
    camera.RebuildBasis();
}

} // namespace

void InitializeDefaultSession(entt::registry& reg, RuntimeSessionState& session, StrView hero_name,
                              const GameContent& content) {
    (void)hero_name;
    systems::RegisterStatReactors(reg);

    auto allies = reg.view<systems::IsAlly>();
    reg.destroy(allies.begin(), allies.end());
    auto enemies = reg.view<systems::IsEnemy>();
    reg.destroy(enemies.begin(), enemies.end());
    (void)systems::ResolveDirtyStats(reg);

    session.roster = {};
    session.inventory = {};
    session.inventory.currency = kInitialCurrency;
    (void)systems::AddStack(session.inventory, kHerbItemId, kInitialHerbQuantity);

    const entt::entity hero = reg.create();
    systems::BaseAttributes base{};
    base.level = 1;
    base.max_hp = kInitialHeroHp;
    base.max_ap = kInitialHeroAp;
    base.power = kInitialHeroPower;
    base.defense = kInitialHeroDefense;
    base.agility = kInitialHeroAgility;
    base.intelligence = kInitialHeroIntelligence;
    reg.emplace<systems::BaseAttributes>(hero, base);
    reg.emplace<systems::Vitals>(hero, systems::Vitals{base.max_hp, base.max_ap, 0.0, systems::kDefaultAtbThreshold});
    reg.emplace<systems::PartyCondition>(hero, systems::PartyCondition{
                                                   .status_mask = systems::kStatusNone,
                                                   .fatigue = 0,
                                                   .willpower = static_cast<i64>(kDefaultStartingWillpower),
                                                   .max_willpower = static_cast<i64>(kDefaultStartingWillpower),
                                                   .joined = true,
                                               });
    reg.emplace<systems::DragonGenes>(hero);
    reg.emplace<systems::MasterApprenticeship>(hero);
    reg.emplace<systems::IsAlly>(hero);
    (void)systems::AddPartyMember(session.roster, hero, true);
    (void)systems::ResolveDirtyStats(reg);

    session.scaling_config.enabled = true;
    session.encounters_won = 0u;
    session.total_exp_earned = 0;
    session.total_zenny_earned = 0;
    session.leader_form = CharacterForm::RyuChild;
    session.pending_config_return_camp = false;
    session.area_is_safe_zone = false;

    if (session.save_slots.size() < kDefaultSaveSlotCount) {
        session.save_slots.resize(kDefaultSaveSlotCount);
    }
    PopulateDomainRegistryFromContent(session.domain_registry, content);
}

u32 AreaTransitionController::FindAreaIndex(const GameContent& content, StrView area_id) noexcept {
    for (u32 i = 0u; i < content.areas.size(); ++i) {
        if (content.areas[i].area_id == area_id) return i;
    }
    return 0u;
}

const FieldMap* AreaTransitionController::ResolveArea(const GameContent& content, u32 area_index) noexcept {
    if (area_index < content.areas.size()) return &content.areas[area_index];
    return content.areas.empty() ? nullptr : &content.areas.front();
}

void AreaTransitionController::BeginLoad(const GameContent& content, const AreaLoadRequest& request) {
    m_request = request;
    if (m_request.area_id.empty()) {
        m_request.area_id = !content.areas.empty() ? content.areas.front().area_id : Str(kDefaultStartAreaId);
    }
    m_ticks_remaining = request.loading_ticks;
    m_phase = LoadingPhase::Preparing;
}

void AreaTransitionController::ExecuteLoadNow(const AreaLoadRequest& request, AreaLoadContext& ctx) {
    m_request = request;
    PopulateDomainRegistryFromContent(ctx.session.domain_registry, ctx.content);

    StrView resolved_id = kDefaultStartAreaId;
    if (!m_request.area_id.empty()) {
        resolved_id = StrView(m_request.area_id);
    } else if (!ctx.content.areas.empty()) {
        resolved_id = StrView(ctx.content.areas.front().area_id);
    }
    ctx.area_index = FindAreaIndex(ctx.content, resolved_id);
    ctx.scene_id = m_request.scene_id;
    ctx.scene_step = m_request.scene_step;

    const FieldMap* area = ResolveArea(ctx.content, ctx.area_index);
    const u32 chapter = area != nullptr ? area->initial_chapter : 0u;
    ctx.story = {};
    ctx.story.chapter = chapter;
    ctx.story.scenario = chapter;
    ctx.story.scene = ctx.scene_id;
    ctx.story.step = ctx.scene_step;

    ResetCameraForArea(ctx.camera, area, m_request.spawn_pos);

    m_spawned_triggers = 0u;
    if (ctx.features.enable_triggers) {
        const u32 area_num = ParseAreaIndex(resolved_id).value_or(ctx.area_index);
        SpawnAreaTriggers(ctx.world, chapter, area_num);
        m_spawned_triggers = static_cast<u32>(ctx.world.Registry().view<const FieldTrigger>().size());
    }

    const systems::AreaId typed_area{resolved_id};
    (void)ctx.session.domain_registry.DispatchAreaEnter(ctx.world.Registry(), typed_area);
    const auto* entry = ctx.session.domain_registry.FindArea(resolved_id);
    ctx.session.area_is_safe_zone = entry != nullptr && entry->safe_zone;

    if (m_request.fade_in_frames > 0u) {
        ctx.fade.Start(FadeKind::BlackIn, m_request.fade_in_frames);
    }
    m_phase = LoadingPhase::Ready;
}

AreaLoadResult AreaTransitionController::Tick(AreaLoadContext& ctx) {
    if (m_phase == LoadingPhase::Preparing) {
        if (m_ticks_remaining > 0u) {
            --m_ticks_remaining;
            return AreaLoadResult::Loading;
        }
        m_phase = LoadingPhase::Spawning;
        ExecuteLoadNow(m_request, ctx);
        return AreaLoadResult::Complete;
    }
    if (m_phase == LoadingPhase::Spawning) {
        ExecuteLoadNow(m_request, ctx);
        return AreaLoadResult::Complete;
    }
    return AreaLoadResult::Complete;
}

void AreaTransitionController::Render(sim::RenderFrameOutput& frame, Span<const sim::RenderImage> art,
                                      f32 ratio) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    const ViewportCanvas c = MakeViewportCanvas(ratio);
    DrawPanelBox(frame, art, ratio, c.X(kLoadPanelX), c.Y(kLoadPanelY), c.W(kLoadPanelW), c.H(kLoadPanelH));
    const Str title = m_request.area_id.empty() ? Str("Loading...") : ("Loading " + m_request.area_id);
    Label(frame, c.X(kLoadTitleX), c.Y(kLoadTitleY), c.H(kLoadTextHeight), title, kLoadTextColor);
    f32 fill = 1.0f;
    if (m_phase == LoadingPhase::Preparing) {
        fill = kLoadPhasePreparingFill;
    } else if (m_phase == LoadingPhase::Spawning) {
        fill = kLoadPhaseSpawningFill;
    }
    DrawGauge(frame, c.X(kLoadBarX), c.Y(kLoadBarY), c.W(kLoadBarW), c.H(kLoadBarH), fill, kLoadBarColor);
    frame.location = m_request.area_id;
}

} // namespace bof3
