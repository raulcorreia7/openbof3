#include <bof3/systems/battle.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/ui_contracts.hpp>
#include <engine/base/io/dev_overlay.hpp>
#include <engine/base/sha256.hpp>
#include <engine/client/notification_center.hpp>
#include <engine/client/ui_backend.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/sim/save_schema.hpp>
#include <openbof/modding/subsystem_registry.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <memory>
#include <vector>

namespace {

using namespace bof3::systems;
using core::operator""_id;

constexpr i64 kSwapPartyCount = 6;
constexpr i64 kHeroHp = 400;
constexpr i64 kHeroAp = 80;
constexpr i64 kHeroPower = 75;
constexpr f32 kSamplePhase = 0.25f;
constexpr u32 kSpriteFrameCount = 8u;
constexpr u32 kRigFrameCount = 12u;
constexpr u32 kMeshFrameCount = 24u;
constexpr f32 kWarningTtlSec = 4.0f;
constexpr u8 kWarningPriority = 2u;
constexpr u32 kSaveStateTag = 0x53574150u;
constexpr i32 kLowPriority = 10;
constexpr i32 kMidPriority = 20;
constexpr i32 kHighPriority = 30;
constexpr core::StrID kUIBackendTag = "test.ui_backend"_id;
constexpr core::StrID kUIMenuTag = "test.ui_menu"_id;
constexpr core::StrID kBattleRulesTag = "test.battle_rules"_id;
constexpr core::StrID kAssetValid = "char.ryu"_id;
constexpr core::StrID kAssetMissingMesh = "char.missing_3d"_id;
constexpr core::StrID kClipIdle = "idle"_id;
constexpr core::StrID kSocketWeapon = "hand_r"_id;

class UIBackendAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUIBackendTag;
    UIBackendAdapter(StrView id, std::unique_ptr<client::IUIBackend> backend)
        : m_id(id), m_backend(std::move(backend)) {}
    [[nodiscard]] core::StrID TypeTag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView ImplId() const noexcept override { return m_id; }
    [[nodiscard]] client::IUIBackend& Backend() noexcept { return *m_backend; }

private:
    Str m_id;
    std::unique_ptr<client::IUIBackend> m_backend;
};

class MenuAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUIMenuTag;
    MenuAdapter(StrView id, std::unique_ptr<IGameUI> menu) : m_id(id), m_menu(std::move(menu)) {}
    [[nodiscard]] core::StrID TypeTag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView ImplId() const noexcept override { return m_id; }
    [[nodiscard]] IGameUI& Menu() noexcept { return *m_menu; }

private:
    Str m_id;
    std::unique_ptr<IGameUI> m_menu;
};

class RulesAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kBattleRulesTag;
    RulesAdapter(StrView id, std::unique_ptr<IBattleRules> rules) : m_id(id), m_rules(std::move(rules)) {}
    [[nodiscard]] core::StrID TypeTag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView ImplId() const noexcept override { return m_id; }
    [[nodiscard]] const IBattleRules& Rules() const noexcept { return *m_rules; }

private:
    Str m_id;
    std::unique_ptr<IBattleRules> m_rules;
};

class StubVisualBackend final : public client::IVisualBackend {
public:
    StubVisualBackend(client::VisualKind kind, StrView id, u32 frames, core::StrID rejected_asset = {})
        : m_kind(kind), m_id(id), m_frames(frames), m_rejected_asset(rejected_asset) {}

    [[nodiscard]] client::VisualKind Kind() const noexcept override { return m_kind; }
    [[nodiscard]] StrView BackendId() const noexcept override { return m_id; }
    [[nodiscard]] core::Expected<void, client::VisualError> LoadAsset(core::StrID asset_id) override {
        if (m_rejected_asset && asset_id == m_rejected_asset) {
            return std::unexpected(client::VisualError::AssetLoadFailed);
        }
        return {};
    }
    [[nodiscard]] core::Expected<client::VisualClipSample, client::VisualError>
    SampleClip(core::StrID, core::StrID clip_id, f32 normalized_phase) const override {
        return client::VisualClipSample{clip_id, normalized_phase, client::SampleFrameIndex(normalized_phase, m_frames),
                                        m_frames};
    }
    [[nodiscard]] core::Expected<client::SocketTransform, client::VisualError> SampleSocket(core::StrID, core::StrID,
                                                                                            f32) const override {
        client::SocketTransform out{};
        out.position.x = static_cast<f32>(m_frames);
        return out;
    }

private:
    client::VisualKind m_kind;
    Str m_id;
    u32 m_frames;
    core::StrID m_rejected_asset{};
};

std::vector<byte> MakeBytes(StrView text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

Str ReadVfsText(const io::Vfs& table, StrView path) {
    auto file = table.Open(path);
    if (!file) {
        return {};
    }
    Str out(static_cast<usize>((*file)->size()), '\0');
    const auto read = (*file)->ReadAt(0u, std::as_writable_bytes(std::span(out)));
    return (read && *read == out.size()) ? out : Str{};
}

Str SnapshotPartySha256(const entt::registry& reg, const PartyRoster& roster) {
    std::vector<byte> raw;
    raw.reserve(roster.ActiveCount() * sizeof(i64) * 2u);
    for (const entt::entity member : roster.active_members) {
        const auto& res = reg.get<ResolvedAttributes>(member);
        const auto& vit = reg.get<Vitals>(member);
        const i64 pair[2] = {res.power, vit.hp};
        const usize offset = raw.size();
        raw.resize(offset + sizeof(pair));
        std::memcpy(raw.data() + offset, pair, sizeof(pair));
    }
    sim::SaveEnvelope env{};
    env.records.push_back({"sim.party", kSaveStateTag, std::move(raw)});
    const auto encoded = sim::EncodeSaveV2(env);
    REQUIRE(encoded.has_value());
    return core::Sha256Hex(*encoded);
}

} // namespace

TEST_CASE("scenario live_swap_and_save_v2: SubsystemRegistry swaps preserve simulation hash") {
    entt::registry reg;
    RegisterStatReactors(reg);
    PartyRoster roster;
    for (i64 i = 0; i < kSwapPartyCount; ++i) {
        const entt::entity member = reg.create();
        BaseAttributes base{};
        base.max_hp = kHeroHp + i;
        base.max_ap = kHeroAp;
        base.power = kHeroPower + i;
        reg.emplace<BaseAttributes>(member, base);
        reg.emplace<Vitals>(member, Vitals{base.max_hp, base.max_ap});
        reg.emplace<IsAlly>(member);
        REQUIRE(AddPartyMember(roster, member, true));
    }
    CHECK(ResolveDirtyStats(reg) == static_cast<usize>(kSwapPartyCount));
    const Str baseline_hash = SnapshotPartySha256(reg, roster);

    openbof::SubsystemRegistry registry;
    REQUIRE(registry.RegisterImpl(
        openbof::subsystem_slots::kUIBackend, "overlay",
        std::make_shared<UIBackendAdapter>("overlay", std::make_unique<client::NativeOverlayBackend>()), kLowPriority));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kUIBackend, "rmlui",
                                  std::make_shared<UIBackendAdapter>("rmlui", std::make_unique<client::RmlUiBackend>()),
                                  kMidPriority));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kUIMenu, "bof3.classic",
                                  std::make_shared<MenuAdapter>("bof3.classic", std::make_unique<ClassicMenuUI>()),
                                  kLowPriority));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kUIMenu, "bof3.modern",
                                  std::make_shared<MenuAdapter>("bof3.modern", std::make_unique<ModernMenuUI>()),
                                  kMidPriority));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kBattleRules, "vanilla",
                                  std::make_shared<RulesAdapter>("vanilla", std::make_unique<VanillaRules>()),
                                  kLowPriority));
    REQUIRE(registry.RegisterImpl(openbof::subsystem_slots::kBattleRules, "modern",
                                  std::make_shared<RulesAdapter>("modern", std::make_unique<ModernRules>()),
                                  kMidPriority));

    REQUIRE(registry.Select(openbof::subsystem_slots::kUIBackend, "overlay"));
    CHECK(registry.ResolveAs<UIBackendAdapter>(openbof::subsystem_slots::kUIBackend)->Backend().BackendName() ==
          "native_overlay");
    REQUIRE(registry.Select(openbof::subsystem_slots::kUIBackend, "rmlui"));
    CHECK(registry.ResolveAs<UIBackendAdapter>(openbof::subsystem_slots::kUIBackend)->Backend().BackendName() ==
          "rmlui");

    const MenuViewModel vm = BuildMenuViewModel(reg, roster);
    REQUIRE(registry.Select(openbof::subsystem_slots::kUIMenu, "bof3.classic"));
    auto classic = registry.ResolveAs<MenuAdapter>(openbof::subsystem_slots::kUIMenu);
    classic->Menu().Sync(vm);
    CHECK(classic->Menu().StyleName() == kClassicStyleName);
    REQUIRE(registry.Select(openbof::subsystem_slots::kUIMenu, "bof3.modern"));
    auto modern_ui = registry.ResolveAs<MenuAdapter>(openbof::subsystem_slots::kUIMenu);
    modern_ui->Menu().Sync(vm);
    CHECK(modern_ui->Menu().StyleName() == kModernStyleName);

    REQUIRE(registry.Select(openbof::subsystem_slots::kBattleRules, "vanilla"));
    CHECK(registry.ResolveAs<RulesAdapter>(openbof::subsystem_slots::kBattleRules)->Rules().RulesetName() ==
          kVanillaRulesetName);
    REQUIRE(registry.Select(openbof::subsystem_slots::kBattleRules, "modern"));
    CHECK(registry.ResolveAs<RulesAdapter>(openbof::subsystem_slots::kBattleRules)->Rules().RulesetName() ==
          kModernRulesetName);

    CHECK(SnapshotPartySha256(reg, roster) == baseline_hash);
}

TEST_CASE("scenario live_swap_and_save_v2: VisualRegistry fallback and DevOverlay isolation") {
    client::NotificationCenter notifications;
    client::VisualRegistry visuals;
    visuals.SetWarningCallback([&notifications](StrView msg) {
        (void)notifications.Push({client::NotificationSeverity::Warning, "visual.fallback"_id, "Visual Fallback", msg,
                                  kWarningTtlSec, kWarningPriority, true});
    });

    REQUIRE(visuals.RegisterBackend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Sprite, "sprite", kSpriteFrameCount), kLowPriority));
    REQUIRE(visuals.RegisterBackend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Rig2D, "rig2d", kRigFrameCount, kAssetMissingMesh),
        kMidPriority));
    REQUIRE(visuals.RegisterBackend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Mesh3D, "mesh3d", kMeshFrameCount, kAssetMissingMesh),
        kHighPriority));

    const std::array<client::VisualKind, 3> mesh_pref{client::VisualKind::Mesh3D, client::VisualKind::Rig2D,
                                                      client::VisualKind::Sprite};
    const auto mesh_ok = visuals.ResolveAsset(kAssetValid, mesh_pref);
    REQUIRE(mesh_ok.has_value());
    CHECK((*mesh_ok)->Kind() == client::VisualKind::Mesh3D);
    CHECK(visuals.SampleClip(kAssetValid, kClipIdle, kSamplePhase)->frame_count == kMeshFrameCount);
    const auto sock = visuals.SampleSocket(kAssetValid, kSocketWeapon, kSamplePhase);
    REQUIRE(sock.has_value());
    CHECK(sock->position.x == doctest::Approx(static_cast<f32>(kMeshFrameCount)));

    const std::array<client::VisualKind, 1> sprite_pref{client::VisualKind::Sprite};
    CHECK((*visuals.ResolveAsset(kAssetValid, sprite_pref))->Kind() == client::VisualKind::Sprite);
    CHECK(visuals.SampleClip(kAssetValid, kClipIdle, kSamplePhase)->frame_count == kSpriteFrameCount);

    const auto fallback = visuals.ResolveAsset(kAssetMissingMesh, mesh_pref);
    REQUIRE(fallback.has_value());
    CHECK((*fallback)->Kind() == client::VisualKind::Sprite);
    CHECK(notifications.ActiveCount() >= 1u);

    auto base_mount = io::MakeMemoryMount({{"config/ui.toml", MakeBytes("theme = \"classic\"")}});
    auto dev_root = io::MakeMemoryMount({{"dev/config/ui.toml", MakeBytes("theme = \"modern\"")}});
    REQUIRE(base_mount.has_value());
    REQUIRE(dev_root.has_value());

    io::Vfs vfs_table;
    CHECK(vfs_table.Add(*base_mount, kLowPriority) != 0u);
    CHECK(ReadVfsText(vfs_table, "config/ui.toml") == "theme = \"classic\"");

    io::DevOverlay overlay;
    REQUIRE(overlay.AttachFromRoot(vfs_table, *dev_root));
    CHECK(overlay.IsOverridden(vfs_table, "config/ui.toml"));
    CHECK(ReadVfsText(vfs_table, "config/ui.toml") == "theme = \"modern\"");
    REQUIRE(overlay.Detach(vfs_table));
    CHECK(!overlay.Active());
    CHECK(ReadVfsText(vfs_table, "config/ui.toml") == "theme = \"classic\"");
}
