#include <bof3/battle_ai_director.hpp>
#include <bof3/dialogue_facial_bridge.hpp>
#include <bof3/ui/bof3_ui_system.hpp>

#include <array>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace {

using namespace bof3;
using namespace bof3::ui;
namespace fs = std::filesystem;

constexpr usize kPackEnemyCount = 8u;
constexpr i32 kWhelpTier = -5;
constexpr i32 kStandardTier = 0;
constexpr i32 kBroodTier = 6;
constexpr i32 kKaiserTier = 16;
constexpr i32 kPartyLevelMid = 60;
constexpr i32 kPartyLevelPost99 = 160;
constexpr i32 kMaxLevelPost99 = 255;
constexpr f32 kLowPartyHp = 0.25f;
constexpr f32 kHealthyPartyHp = 0.95f;
constexpr f32 kPeakElapsedSec = 9.0f;
constexpr f32 kFixedDtSec = 0.25f;
constexpr f32 kGlobalCooldownWaitSec = 1.6f;
constexpr f64 kPhaseTwoHp = 0.55;
constexpr f64 kEnragedHp = 0.20;
constexpr f32 kSafeTopDp = 36.0f;
constexpr f32 kSafeRightDp = 48.0f;
constexpr f32 kSafeBottomDp = 28.0f;
constexpr f32 kSafeLeftDp = 44.0f;
constexpr u32 kElderBossAiId = 44u;
constexpr usize kExpectedStyleCount = 4u;
constexpr usize kExpectedComponentCount = 8u;
constexpr usize kExpectedScreenCount = 7u;
constexpr u32 kReplaySteps = 12u;
constexpr u32 kFacialSteps = 45u;
constexpr f32 kFacialDtSec = 1.0f / 60.0f;
constexpr f32 kMouthActiveThreshold = 0.05f;
constexpr u16 kMaxStandardAoeCap = 1u;
constexpr u16 kMaxKaiserAoeCap = 2u;

[[nodiscard]] core::Str ReadText(const fs::path& path) {
    std::ifstream in(path);
    REQUIRE_MESSAGE(in.good(), path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct PackFixture {
    entt::registry reg;
    std::array<entt::entity, kPackEnemyCount> enemies{};
    entt::entity boss = entt::null;
};

void PopulateEightAoePack(PackFixture& fx, BattleAiDirector& director) {
    for (auto& enemy : fx.enemies) {
        enemy = fx.reg.create();
        REQUIRE(director.RegisterEnemy({.entity = enemy, .role = EnemyAiRole::AoE}));
    }
    fx.boss = fx.reg.create();
    REQUIRE(director.RegisterBoss({.entity = fx.boss, .role = EnemyAiRole::Boss, .boss_ai_id = kElderBossAiId}));
}

[[nodiscard]] entt::entity FindAoeHolder(const std::vector<BattleAiAction>& actions) {
    const auto aoe_pool = sim::BuiltinPoolId(sim::BuiltinTicketPool::HeavyAoE);
    for (const auto& act : actions) {
        if (act.pool_id == aoe_pool) return act.entity;
    }
    return entt::null;
}

TEST_CASE("battle_ai_director: DragonTrial scales Valve intensity across Whelp/Standard/Brood/Kaiser") {
    const auto whelp = EvaluateDirectorIntensity(
        {kWhelpTier, kPartyLevelMid, systems::kTrialLegacyCapLevel, kLowPartyHp, kPeakElapsedSec});
    const auto standard = EvaluateDirectorIntensity(
        {kStandardTier, kPartyLevelMid, systems::kTrialLegacyCapLevel, kHealthyPartyHp, 0.0f});
    const auto brood = EvaluateDirectorIntensity(
        {kBroodTier, kPartyLevelMid, systems::kTrialLegacyCapLevel, kHealthyPartyHp, kPeakElapsedSec});
    const auto kaiser =
        EvaluateDirectorIntensity({kKaiserTier, kPartyLevelPost99, kMaxLevelPost99, kHealthyPartyHp, kPeakElapsedSec});

    CHECK(whelp.phase == sim::DirectorPhase::Relax);
    CHECK(standard.phase == sim::DirectorPhase::BuildUp);
    CHECK(brood.phase == sim::DirectorPhase::Peak);
    CHECK(kaiser.phase == sim::DirectorPhase::Peak);
    CHECK(whelp.intensity < standard.intensity);
    CHECK(standard.intensity < brood.intensity);
    CHECK(brood.intensity < kaiser.intensity);
}

TEST_CASE("battle_ai_director: 8-enemy pack prevents AoE dogpiling and replays deterministically") {
    for (const i32 tier : {kWhelpTier, kStandardTier, kBroodTier, kKaiserTier}) {
        const DirectorPacingInput pacing{tier, kPartyLevelMid, systems::kTrialLegacyCapLevel, kHealthyPartyHp,
                                         kPeakElapsedSec};
        PackFixture fx_a;
        PackFixture fx_b;
        BattleAiDirector dir_a;
        BattleAiDirector dir_b;
        dir_a.Configure(pacing);
        dir_b.Configure(pacing);
        PopulateEightAoePack(fx_a, dir_a);
        PopulateEightAoePack(fx_b, dir_b);

        const u16 max_aoe = dir_a.EffectiveCapacity(sim::BuiltinTicketPool::HeavyAoE);
        CHECK(max_aoe <= kMaxKaiserAoeCap);
        if (tier == kWhelpTier) CHECK(max_aoe == kMaxStandardAoeCap);
        for (u32 step = 0u; step < kReplaySteps; ++step) {
            const auto acts_a = dir_a.Tick(kFixedDtSec);
            const auto acts_b = dir_b.Tick(kFixedDtSec);
            CHECK(acts_a.size() == acts_b.size());
            CHECK(dir_a.ActiveLeaseCount(sim::BuiltinTicketPool::HeavyAoE) <= max_aoe);
            CHECK(dir_a.ActiveLeaseCount(sim::BuiltinTicketPool::HeavyAoE) < kPackEnemyCount);
            CHECK(dir_a.ActiveLeaseCount(sim::BuiltinTicketPool::BossSignature) <= 1u);
            for (usize i = 0u; i < acts_a.size(); ++i) {
                CHECK(acts_a[i].pool_id == acts_b[i].pool_id);
                CHECK(acts_a[i].lease.generation == acts_b[i].lease.generation);
                CHECK(acts_a[i].boss_signature == acts_b[i].boss_signature);
            }
        }
    }
}

TEST_CASE("battle_ai_director: stun/KO reclaims tickets instantly and Boss HFSM preempts phases") {
    PackFixture fx;
    BattleAiDirector director;
    director.Configure({kStandardTier, kPartyLevelMid, systems::kTrialLegacyCapLevel, kHealthyPartyHp, 0.0f});
    PopulateEightAoePack(fx, director);

    CHECK(director.BossStateId() == kBossStatePhaseOne);
    const entt::entity aoe_holder = FindAoeHolder(director.Tick(kFixedDtSec));
    REQUIRE(aoe_holder != entt::null);
    CHECK(director.ActiveLeaseCount(sim::BuiltinTicketPool::HeavyAoE) == 1u);
    CHECK(director.SetEntityStunned(aoe_holder, true) == 1u);
    CHECK(director.ActiveLeaseCount(sim::BuiltinTicketPool::HeavyAoE) == 0u);
    CHECK(director.RevokedTicketCount() == 1u);

    const entt::entity next_holder = FindAoeHolder(director.Tick(kGlobalCooldownWaitSec));
    REQUIRE(next_holder != entt::null);
    CHECK(next_holder != aoe_holder);

    director.UpdateBossHpRatio(kPhaseTwoHp);
    CHECK(director.BossStateId() == kBossStateTransition);
    CHECK(director.BossPhasePreemptCount() == 1u);
    CHECK(director.ActiveLeaseCount(sim::BuiltinTicketPool::HeavyAoE) == 0u);

    bool saw_signature = false;
    for (const auto& act : director.Tick(kFixedDtSec)) {
        saw_signature = saw_signature || (act.boss_signature && act.phase_preempted);
    }
    CHECK(saw_signature);
    (void)director.Tick(kFixedDtSec);
    CHECK(director.BossStateId() == kBossStatePhaseTwo);

    director.UpdateBossHpRatio(kEnragedHp);
    CHECK(director.BossPhasePreemptCount() == 2u);
    (void)director.Tick(kFixedDtSec);
    (void)director.Tick(kFixedDtSec);
    CHECK(director.BossStateId() == kBossStateEnraged);

    CHECK(director.SetEntityDefeated(fx.boss) <= 1u);
    CHECK(director.BossStateId() == kBossStateDefeated);
    CHECK(director.ActiveLeaseCount(sim::BuiltinTicketPool::BossSignature) == 0u);
    sim::TicketSnapshot snap{};
    director.CaptureSnapshot(snap);
    CHECK(snap.pool_count == sim::kBuiltinTicketPoolCount);
    CHECK(snap.trace_count > 0u);
}

TEST_CASE("dialogue_facial_bridge: emits speaker mood and typewriter syllable pulses into FacialRig") {
    DialogueStory story{
        .id = "bridge_demo",
        .initial = "n1",
        .nodes = {DialogueNode{.id = "n1", .body = DialogueLine{"spk", "line1", "end"}},
                  DialogueNode{.id = "end", .body = DialogueEnd{"done"}}},
    };
    const auto resolve = [](void*, std::string_view key, std::string_view) noexcept -> std::string_view {
        if (key == "spk") return "Nina";
        if (key == "line1") return "Thank you so much! We made it!";
        return key;
    };
    DialogueContext ctx{};
    ctx.resolve_text = resolve;
    DialogueRunner runner{story, ctx};
    REQUIRE(runner.Start());

    DialogueFacialBridge bridge;
    bridge.BindFrame(runner.Frame());
    CHECK(bridge.CurrentMood() == client::FacialMood::Happy);
    client::FacialRig rig;
    bool saw_syllable = false;
    bool saw_mouth_open = false;
    for (u32 i = 0u; i < kFacialSteps; ++i) {
        DialogueFacialEvent ev{};
        if (bridge.Step(kFacialDtSec, ev)) {
            if (ev.mood_changed) rig.SetMood(ev.mood);
            if (ev.has_syllable) {
                saw_syllable = true;
                rig.FeedDialogueSyllable(ev.codepoint, ev.syllable_duration_sec);
            }
        }
        rig.Update(kFacialDtSec);
        saw_mouth_open = saw_mouth_open || rig.State().mouth_open > kMouthActiveThreshold;
    }
    CHECK(saw_syllable);
    CHECK(saw_mouth_open);
    CHECK(rig.State().mood == client::FacialMood::Happy);
    CHECK(DialogueFacialBridge::InferMood("Wait... are you serious?!") == client::FacialMood::Surprised);
    CHECK(DialogueFacialBridge::InferMood("[mood:angry] Stand aside.") == client::FacialMood::Angry);
    CHECK(DialogueFacialBridge::InferMood("Alas, we are too late...") == client::FacialMood::Sad);
}

TEST_CASE("bof3_ui_system: startup UIScreenValidator pass and --safe-inset-* sync") {
    const fs::path root{BOF3_UI_DIR};
    std::vector<core::Str> asset_paths;
    std::vector<std::pair<core::Str, core::Str>> styles;
    std::vector<std::pair<core::Str, core::Str>> components;
    std::vector<std::pair<core::Str, core::Str>> screens;
    for (const auto& subdir : {"styles", "components", "screens"}) {
        for (const auto& entry : fs::directory_iterator(root / subdir)) {
            if (!entry.is_regular_file()) continue;
            const core::Str rel = core::Str{subdir} + "/" + entry.path().filename().string();
            const core::Str text = ReadText(entry.path());
            asset_paths.push_back(rel);
            if (core::StrView{subdir} == "styles") styles.emplace_back(rel, text);
            if (core::StrView{subdir} == "components") components.emplace_back(rel, text);
            if (core::StrView{subdir} == "screens") screens.emplace_back(rel, text);
        }
    }
    CHECK(styles.size() == kExpectedStyleCount);
    CHECK(components.size() == kExpectedComponentCount);
    CHECK(screens.size() == kExpectedScreenCount);

    Bof3UISystem ui;
    ui.SetKnownAssetPaths(std::move(asset_paths));
    const UIValidationReport report = ui.ValidateStartup(styles, components, screens);
    const char* err = report.errors.empty() ? "" : report.errors[0].c_str();
    CHECK_MESSAGE(report.Ok(), err);
    CHECK(ui.LastValidation().Ok());

    client::NativeOverlayBackend overlay;
    ui.AttachBackend(&overlay);
    ui.SetSafeAreaInsets({kSafeTopDp, kSafeRightDp, kSafeBottomDp, kSafeLeftDp});
    CHECK(overlay.DataStore().GetString("--safe-inset-top") == "36dp");
    CHECK(overlay.DataStore().GetString("--safe-inset-right") == "48dp");
    CHECK(overlay.DataStore().GetString("--safe-inset-bottom") == "28dp");
    CHECK(overlay.DataStore().GetString("--safe-inset-left") == "44dp");
    CHECK(overlay.DataStore().GetFloat("safe_area.top_dp") == doctest::Approx(static_cast<f64>(kSafeTopDp)));
}

TEST_CASE("battle_ai_director & dialogue_facial_bridge: disabled mode performs zero work") {
    PackFixture fx;
    BattleAiDirector director;
    PopulateEightAoePack(fx, director);
    director.SetEnabled(false);
    CHECK_FALSE(director.IsEnabled());
    CHECK(director.Tick(kFixedDtSec).empty());
    CHECK(director.Coordinator().SimTimeSec() == doctest::Approx(0.0f));
    CHECK(director.Coordinator().PendingBidCount() == 0u);
    CHECK(director.Coordinator().TotalActiveLeaseCount() == 0u);
    director.UpdateBossHpRatio(kEnragedHp);
    CHECK(director.BossPhasePreemptCount() == 0u);

    DialogueStory story{
        .id = "disabled_demo",
        .initial = "n1",
        .nodes = {DialogueNode{.id = "n1", .body = DialogueLine{"s", "t", "end"}},
                  DialogueNode{.id = "end", .body = DialogueEnd{"done"}}},
    };
    DialogueRunner runner{story, {}};
    REQUIRE(runner.Start());
    DialogueFacialBridge bridge;
    bridge.SetEnabled(false);
    CHECK_FALSE(bridge.IsEnabled());
    bridge.BindFrame(runner.Frame());
    DialogueFacialEvent ev{};
    CHECK_FALSE(bridge.Step(kFacialDtSec, ev));
    CHECK(bridge.CursorBytes() == 0u);
    client::FacialRig rig;
    bridge.ApplyToRig(kFacialDtSec, rig);
    CHECK(rig.State().mouth_open == doctest::Approx(0.0f));
}

} // namespace
