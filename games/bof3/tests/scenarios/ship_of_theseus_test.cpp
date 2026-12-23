#include <bof3/systems/battle.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/ui_contracts.hpp>
#include <bof3/ui/bof3_ui_system.hpp>
#include <engine/base/arena.hpp>
#include <engine/base/sha256.hpp>
#include <engine/client/error_assets.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/client/pixel_aa.hpp>
#include <engine/client/sprite_shadow.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/save_schema.hpp>
#include <openbof/modding/subsystem_registry.hpp>

#include "area/area_render_internal.hpp"

#include <array>
#include <doctest/doctest.h>
#include <memory>
#include <vector>

namespace {

using namespace bof3::systems;
using core::operator""_id;

constexpr StrView kModOverlaySlot = "mod.battle_overlay.hud";
constexpr StrView kModAffixSlot = "mod.affix_engine";
constexpr core::StrID kUiSubTag{"sot.ui_backend"};
constexpr core::StrID kAffixSubTag{"sot.affix_engine"};
constexpr core::StrID kHeroAsset{"char.hero"};
constexpr core::StrID kMissingMeshAsset{"mesh.corrupt_sword"};
constexpr core::StrID kClipLimit60{"limit_break_60fps"};
constexpr core::StrID kSocketAura{"aura_root"};
constexpr u32 kSixtyFpsFrames = 60u;
constexpr f32 kViewportW = 1920.0f;
constexpr f32 kViewportH = 1080.0f;
constexpr f32 kStepSec = 1.0f / 60.0f;
constexpr usize kBasePack = 6u;
constexpr i64 kBaseEnemyLevel = 12;
constexpr i64 kScaledTargetLevel = 92;
constexpr i64 kBossHp = 85000;
constexpr i64 kBossPartHp = 12000;
constexpr u32 kSaveTagSot = 0x534F5431u;

class UiSub final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUiSubTag;
    UiSub(StrView id, std::shared_ptr<client::IUIBackend> backend) : m_id(id), m_backend(std::move(backend)) {}
    core::StrID TypeTag() const noexcept override { return kTypeTag; }
    StrView ImplId() const noexcept override { return m_id; }
    std::shared_ptr<client::IUIBackend> Backend() const noexcept { return m_backend; }

private:
    Str m_id;
    std::shared_ptr<client::IUIBackend> m_backend;
};

class AffixSub final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kAffixSubTag;
    AffixSub(StrView id, i32 bonus, bool avail = true) : m_id(id), m_bonus(bonus), m_avail(avail) {}
    core::StrID TypeTag() const noexcept override { return kTypeTag; }
    StrView ImplId() const noexcept override { return m_id; }
    bool Available() const noexcept override { return m_avail; }
    i32 Bonus() const noexcept { return m_bonus; }
    void SetAvailable(bool v) noexcept { m_avail = v; }

private:
    Str m_id;
    i32 m_bonus = 0;
    bool m_avail = true;
};

class ModernVisualBackend final : public client::IVisualBackend {
public:
    ModernVisualBackend(client::VisualKind kind, StrView id, u32 frames, core::StrID missing = {})
        : m_kind(kind), m_id(id), m_frames(frames), m_missing(missing) {}
    client::VisualKind Kind() const noexcept override { return m_kind; }
    StrView BackendId() const noexcept override { return m_id; }
    core::Expected<void, client::VisualError> LoadAsset(core::StrID asset_id) override {
        if (m_missing && asset_id == m_missing) return std::unexpected(client::VisualError::AssetLoadFailed);
        return {};
    }
    core::Expected<client::VisualClipSample, client::VisualError> SampleClip(core::StrID, core::StrID clip_id,
                                                                             f32 phase) const override {
        return client::VisualClipSample{clip_id, phase, client::SampleFrameIndex(phase, m_frames), m_frames};
    }
    core::Expected<client::SocketTransform, client::VisualError> SampleSocket(core::StrID, core::StrID,
                                                                              f32) const override {
        client::SocketTransform tr{};
        tr.position = {0.0f, 1.5f, 0.0f};
        return tr;
    }

private:
    client::VisualKind m_kind;
    Str m_id;
    u32 m_frames = 1u;
    core::StrID m_missing{};
};

entt::entity SpawnCombatant(entt::registry& reg, bool ally, i64 level, i64 hp, i64 pwr, i64 agi) {
    const entt::entity e = reg.create();
    reg.emplace<BaseAttributes>(e, BaseAttributes{.level = level,
                                                  .max_hp = hp,
                                                  .max_ap = 200,
                                                  .power = pwr,
                                                  .defense = pwr / 2,
                                                  .agility = agi,
                                                  .intelligence = pwr});
    reg.emplace<Vitals>(e, Vitals{hp, 200, 0.0, kDefaultAtbThreshold});
    if (ally)
        reg.emplace<IsAlly>(e);
    else
        reg.emplace<IsEnemy>(e);
    return e;
}

} // namespace

TEST_CASE("ship_of_theseus: all 4 modding use cases operate cleanly together") {
    // Use case 1: Legacy playback path (VanillaRules, NativeOverlayBackend, classic sprite backend).
    openbof::SubsystemRegistry registry;
    auto native_ui = std::make_shared<client::NativeOverlayBackend>();
    auto rml_ui = std::make_shared<client::RmlUiBackend>();
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kUIBackend, "legacy_overlay",
                                  std::make_shared<UiSub>("legacy_overlay", native_ui), 10));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kUIBackend, "rmlui_modern",
                                  std::make_shared<UiSub>("rmlui_modern", rml_ui), 20));
    REQUIRE(registry.Select(openbof::subsystem_slots::kUIBackend, "legacy_overlay"));
    CHECK(registry.ResolveAs<UiSub>(openbof::subsystem_slots::kUIBackend)->Backend()->BackendName() ==
          native_ui->BackendName());

    entt::registry reg;
    RegisterStatReactors(reg);
    auto& battle_ctx = reg.ctx().emplace<BattleContext>();
    battle_ctx.SetRules(std::make_unique<VanillaRules>());
    CHECK(battle_ctx.rules->RulesetName() == kVanillaRulesetName);

    // Use case 2: Character replaced by modern 3D/2D/60fps sprite + extra animations + HD-2D + ErrorAssets fallback.
    client::VisualRegistry visuals;
    client::ErrorAssets error_assets{60u};
    usize error_warnings = 0u;
    error_assets.SetWarningCallback([&error_warnings](const client::MissingAssetWarning&) { ++error_warnings; });
    REQUIRE(visuals.RegisterBackend(
        std::make_shared<ModernVisualBackend>(client::VisualKind::Sprite, "legacy_sprite", 8u), 10));
    REQUIRE(visuals.RegisterBackend(std::make_shared<ModernVisualBackend>(client::VisualKind::Mesh3D, "modern_60fps",
                                                                          kSixtyFpsFrames, kMissingMeshAsset),
                                    30));
    const std::array<client::VisualKind, 2> visual_pref{client::VisualKind::Mesh3D, client::VisualKind::Sprite};
    REQUIRE(visuals.ResolveAsset(kHeroAsset, visual_pref).has_value());
    const auto clip = visuals.SampleClip(kHeroAsset, kClipLimit60, 0.5f);
    REQUIRE(clip.has_value());
    CHECK(clip->frame_count == kSixtyFpsFrames);
    CHECK(visuals.SampleSocket(kHeroAsset, kSocketAura, 0.25f).has_value());

    // Missing mesh falls back to ErrorAssets magenta checkerboard sentinel with throttled warnings.
    CHECK(error_assets.ReportMissingOrCorrupt("mesh/corrupt_sword.glb", client::MissingAssetReason::Corrupt, 1u));
    CHECK_FALSE(error_assets.ReportMissingOrCorrupt("mesh/corrupt_sword.glb", client::MissingAssetReason::Corrupt, 2u));
    CHECK(error_warnings == 1u);
    CHECK(error_assets.Texture().rgba8[0] == client::kErrorMagentaR);
    CHECK(error_assets.MeshMeta().is_sentinel);

    const auto aa = client::ComputePixelAaParams(client::PixelAaConfig{}, 320.0f, kViewportW * 0.5f);
    const auto post = client::PlanHd2dPasses(client::MakeHd2dPostPreset(client::Hd2dPresetId::Hd2dBalanced),
                                             static_cast<u32>(kViewportW), static_cast<u32>(kViewportH));
    const auto shadows = client::ComputeSpriteShadows(
        client::SpriteShadowKind::Combined, client::SpriteShadowCasterDesc{{0.0f, 0.0f, 0.0f}, 0.0f, 1.0f, 2.0f},
        client::SpriteShadowLightDesc{});
    CHECK(post.passes.size() == 6u);
    CHECK(std::isfinite(client::SamplePixelAaCoord(0.5f, 320.0f, aa)));
    CHECK(shadows.contact.visible);
    CHECK(shadows.directional.visible);

    // Use case 3: Battle/field menu replaced by RmlUi overlay + open-slot ResolveChain.
    REQUIRE(registry.RegisterImpl(kModOverlaySlot, "base_hud", std::make_shared<UiSub>("base_hud", native_ui), 10));
    REQUIRE(registry.RegisterImpl(kModOverlaySlot, "rmlui_battle_hud",
                                  std::make_shared<UiSub>("rmlui_battle_hud", rml_ui), 40));
    REQUIRE(registry.Select(openbof::subsystem_slots::kUIBackend, "rmlui_modern"));
    const auto ui_chain = registry.ResolveChainAs<UiSub>(kModOverlaySlot);
    REQUIRE(ui_chain.size() == 2u);
    CHECK(ui_chain[0]->ImplId() == "rmlui_battle_hud");
    CHECK(ui_chain[1]->ImplId() == "base_hud");

    bof3::ui::Bof3UISystem ui_system;
    ui_system.RegisterScreen({bof3::ui::Bof3UIScreen::BattleHud, "<rml><body>Battle</body></rml>",
                              "schema = 1\nid = \"battle\"\n[root]\nkind = \"panel\"\n"});
    ui_system.AttachBackend(registry.ResolveAs<UiSub>(openbof::subsystem_slots::kUIBackend)->Backend().get());
    ui_system.SetTheme(bof3::ui::Bof3UITheme::Modern);
    REQUIRE(ui_system.SetActiveScreen(bof3::ui::Bof3UIScreen::BattleHud));
    (void)ui_system.SyncAndUpdate(kStepSec);
    core::VirtualArena ui_arena;
    client::ArenaUIDrawList draw_list{ui_arena};
    (void)ui_system.Render({kViewportW, kViewportH, 1.0f, &draw_list});

    // Use case 4: Unbounded enemy pack (>8), >999 stats, scaled non-PWR abilities, affixes & multi-phase boss mod.
    auto top_affix = std::make_shared<AffixSub>("overdrive_affix", 25, true);
    auto base_affix = std::make_shared<AffixSub>("core_affix", 10, true);
    REQUIRE(registry.RegisterImpl(kModAffixSlot, "core_affix", base_affix, 10));
    REQUIRE(registry.RegisterImpl(kModAffixSlot, "overdrive_affix", top_affix, 30));
    REQUIRE(registry.ResolveChainAs<AffixSub>(kModAffixSlot).front()->Bonus() == 25);
    top_affix->SetAvailable(false);
    REQUIRE(registry.ResolveChainAs<AffixSub>(kModAffixSlot).front()->Bonus() == 10);

    battle_ctx.SetRules(std::make_unique<ModernRules>());
    EnemyScalingConfig scaling_cfg{};
    scaling_cfg.enabled = true;
    scaling_cfg.boss_scaling_mode = BossScalingMode::TieredBosses;
    scaling_cfg.enemy_pack_scaling = EnemyPackScaling::Swarm;
    const u32 pack_count =
        ComputeUnboundedPackCount(static_cast<u32>(kBasePack), kBaseEnemyLevel, kScaledTargetLevel, scaling_cfg);
    CHECK(pack_count == static_cast<u32>(kBasePack) + 3u);

    PartyRoster roster;
    const entt::entity hero = SpawnCombatant(reg, true, 90, 12000, 1400, 950);
    REQUIRE(AddPartyMember(roster, hero, true));
    std::vector<entt::entity> enemies;
    enemies.reserve(pack_count);
    for (u32 i = 0u; i < pack_count; ++i) {
        const entt::entity foe = SpawnCombatant(reg, false, kBaseEnemyLevel, 4000, 380, 320);
        ApplyUnboundedEnemyScaling(reg, foe, kScaledTargetLevel, scaling_cfg);
        enemies.push_back(foe);
    }

    const entt::entity boss = SpawnCombatant(reg, false, kBaseEnemyLevel, kBossHp, 600, 500);
    const entt::entity shield = SpawnCombatant(reg, false, kBaseEnemyLevel, kBossPartHp, 200, 200);
    reg.emplace<IsBossPart>(shield, IsBossPart{boss, true});
    auto& graph = reg.emplace<BossPhaseGraph>(boss);
    graph.machine.Reset(BossPhase::PhaseOne);
    graph.thresholds.push_back(BossPhaseThreshold{
        BossPhase::PhaseTwo,
        0.65,
        "boss.phase2"_id,
        {StatModifier{{}, entt::null, StatKind::Power, ModifierOp::PercentAdd, 30.0}},
    });
    ApplyUnboundedEnemyScaling(reg, boss, kScaledTargetLevel, scaling_cfg);
    CHECK(ResolveDirtyStats(reg) >= pack_count + 2u);
    CHECK(reg.get<ResolvedAttributes>(boss).power > 999);
    CHECK(IsBossCoreBlocked(reg, boss));

    // Scaled non-PWR enemy spell grows monotonically with tier; Breath stays un-multiplied by enemy exponent.
    const i64 normal_spell =
        ScaleEnemyAbilityValue(350, EnemyAbilityKind::Magic, kBaseEnemyLevel, kScaledTargetLevel, scaling_cfg);
    const i64 super_spell = ScaleEnemyAbilityValue(350, EnemyAbilityKind::Magic, kBaseEnemyLevel, kScaledTargetLevel,
                                                   scaling_cfg, EnemyEncounterTier::SuperBoss);
    CHECK(normal_spell > 350);
    CHECK(super_spell > normal_spell);
    CHECK(ScaleEnemyAbilityValue(350, EnemyAbilityKind::Breath, kBaseEnemyLevel, kScaledTargetLevel, scaling_cfg) ==
          350);

    sim::EventBus bus;
    AffixPrototype aura{};
    aura.id = "affix.sot_tempest"_id;
    aura.name = "Tempest";
    aura.aura = AuraSocket{"aura.tempest"_id,
                           10.0,
                           true,
                           false,
                           {StatModifier{{}, entt::null, StatKind::Agility, ModifierOp::PercentAdd, 15.0}}};
    ApplyAffix(reg, enemies.front(), aura, &bus);
    reg.patch<Vitals>(shield, [](Vitals& v) { v.hp = 0; });
    CHECK(!IsBossCoreBlocked(reg, boss));
    const i64 half_boss_hp = reg.get<ResolvedAttributes>(boss).max_hp / 2;
    reg.patch<Vitals>(boss, [half_boss_hp](Vitals& v) { v.hp = half_boss_hp; });
    const auto phase = EvaluateBossPhases(reg, boss, &bus);
    REQUIRE(phase.has_value());
    CHECK(*phase == BossPhase::PhaseTwo);

    // Ultrawide area projection + deterministic SaveEnvelope v2 round-trip.
    bof3::FieldCamera cam{};
    cam.base_z = 200.0f;
    cam.geom_screen = 160.0f;
    cam.near_z = 128.0f;
    cam.far_z = 4096.0f;
    bof3::area_render_detail::ProjectedQuad pq{};
    const std::array<Vec3, 4> qv{Vec3{-1.0f, 1.5f, -0.5f}, Vec3{1.0f, 1.5f, -0.5f}, Vec3{-1.0f, 0.0f, 0.5f},
                                 Vec3{1.0f, 0.0f, 0.5f}};
    const std::array<Vec2, 4> quv{Vec2{0.0f, 0.0f}, Vec2{1.0f, 0.0f}, Vec2{0.0f, 1.0f}, Vec2{1.0f, 1.0f}};
    CHECK(bof3::area_render_detail::ProjectQuad(cam, bof3::MakeViewportCanvas(21.0f / 9.0f), qv, quv, pq));

    sim::SaveEnvelope env{};
    env.records.push_back({"sot.state", kSaveTagSot, {byte{1}, byte{2}, byte{3}, byte{4}}});
    const auto encoded = sim::EncodeSaveV2(env);
    REQUIRE(encoded.has_value());
    const auto decoded = sim::DecodeSaveV2(*encoded);
    REQUIRE(decoded.has_value());
    CHECK(core::Sha256Hex(decoded->records[0].payload) == core::Sha256Hex(env.records[0].payload));
}
