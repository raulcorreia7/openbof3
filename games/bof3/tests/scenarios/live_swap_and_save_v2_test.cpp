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
constexpr core::StrID kUIBackendTag{"test.ui_backend"};
constexpr core::StrID kUIMenuTag{"test.ui_menu"};
constexpr core::StrID kBattleRulesTag{"test.battle_rules"};
constexpr core::StrID kAssetValid{"char.ryu"};
constexpr core::StrID kAssetMissingMesh{"char.missing_3d"};
constexpr core::StrID kClipIdle{"idle"};
constexpr core::StrID kSocketWeapon{"hand_r"};

class UIBackendAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUIBackendTag;
    UIBackendAdapter(StrView id, std::unique_ptr<client::IUIBackend> backend) : id_(id), backend_(std::move(backend)) {}
    [[nodiscard]] core::StrID type_tag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView impl_id() const noexcept override { return id_; }
    [[nodiscard]] client::IUIBackend& backend() noexcept { return *backend_; }

private:
    Str id_;
    std::unique_ptr<client::IUIBackend> backend_;
};

class MenuAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUIMenuTag;
    MenuAdapter(StrView id, std::unique_ptr<IGameUI> menu) : id_(id), menu_(std::move(menu)) {}
    [[nodiscard]] core::StrID type_tag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView impl_id() const noexcept override { return id_; }
    [[nodiscard]] IGameUI& menu() noexcept { return *menu_; }

private:
    Str id_;
    std::unique_ptr<IGameUI> menu_;
};

class RulesAdapter final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kBattleRulesTag;
    RulesAdapter(StrView id, std::unique_ptr<IBattleRules> rules) : id_(id), rules_(std::move(rules)) {}
    [[nodiscard]] core::StrID type_tag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView impl_id() const noexcept override { return id_; }
    [[nodiscard]] const IBattleRules& rules() const noexcept { return *rules_; }

private:
    Str id_;
    std::unique_ptr<IBattleRules> rules_;
};

class StubVisualBackend final : public client::IVisualBackend {
public:
    StubVisualBackend(client::VisualKind kind, StrView id, u32 frames, core::StrID rejected_asset = {})
        : kind_(kind), id_(id), frames_(frames), rejected_asset_(rejected_asset) {}

    [[nodiscard]] client::VisualKind kind() const noexcept override { return kind_; }
    [[nodiscard]] StrView backend_id() const noexcept override { return id_; }
    [[nodiscard]] core::Expected<void, client::VisualError> load_asset(core::StrID asset_id) override {
        if (rejected_asset_ && asset_id == rejected_asset_) {
            return std::unexpected(client::VisualError::AssetLoadFailed);
        }
        return {};
    }
    [[nodiscard]] core::Expected<client::VisualClipSample, client::VisualError>
    sample_clip(core::StrID, core::StrID clip_id, f32 normalized_phase) const override {
        return client::VisualClipSample{clip_id, normalized_phase,
                                        client::sample_frame_index(normalized_phase, frames_), frames_};
    }
    [[nodiscard]] core::Expected<client::SocketTransform, client::VisualError>
    socket_transform(core::StrID, core::StrID, f32) const override {
        client::SocketTransform out{};
        out.position.x = static_cast<f32>(frames_);
        return out;
    }

private:
    client::VisualKind kind_;
    Str id_;
    u32 frames_;
    core::StrID rejected_asset_{};
};

std::vector<byte> make_bytes(StrView text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

Str read_vfs_text(const io::vfs& table, StrView path) {
    auto file = table.open(path);
    if (!file) {
        return {};
    }
    Str out(static_cast<usize>((*file)->size()), '\0');
    const auto read = (*file)->read_at(0u, std::as_writable_bytes(std::span(out)));
    return (read && *read == out.size()) ? out : Str{};
}

Str snapshot_party_sha256(const entt::registry& reg, const PartyRoster& roster) {
    std::vector<byte> raw;
    raw.reserve(roster.active_count() * sizeof(i64) * 2u);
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
    const auto encoded = sim::encode_save_v2(env);
    REQUIRE(encoded.has_value());
    return core::sha256_hex(*encoded);
}

} // namespace

TEST_CASE("scenario live_swap_and_save_v2: SubsystemRegistry swaps preserve simulation hash") {
    entt::registry reg;
    register_stat_reactors(reg);
    PartyRoster roster;
    for (i64 i = 0; i < kSwapPartyCount; ++i) {
        const entt::entity member = reg.create();
        BaseAttributes base{};
        base.max_hp = kHeroHp + i;
        base.max_ap = kHeroAp;
        base.power = kHeroPower + i;
        reg.emplace<BaseAttributes>(member, base);
        reg.emplace<Vitals>(member, Vitals{base.max_hp, base.max_ap, 0.0, kDefaultAtbThreshold});
        reg.emplace<IsAlly>(member);
        REQUIRE(add_party_member(roster, member, true));
    }
    CHECK(resolve_dirty_stats(reg) == static_cast<usize>(kSwapPartyCount));
    const Str baseline_hash = snapshot_party_sha256(reg, roster);

    openbof::SubsystemRegistry registry;
    REQUIRE(registry.register_impl(
        openbof::subsystem_slots::kUIBackend, "overlay",
        std::make_shared<UIBackendAdapter>("overlay", std::make_unique<client::NativeOverlayBackend>()), kLowPriority));
    REQUIRE(registry.register_impl(
        openbof::subsystem_slots::kUIBackend, "rmlui",
        std::make_shared<UIBackendAdapter>("rmlui", std::make_unique<client::RmlUiBackend>()), kMidPriority));
    REQUIRE(registry.register_impl(openbof::subsystem_slots::kUIMenu, "bof3.classic",
                                   std::make_shared<MenuAdapter>("bof3.classic", std::make_unique<ClassicMenuUI>()),
                                   kLowPriority));
    REQUIRE(registry.register_impl(openbof::subsystem_slots::kUIMenu, "bof3.modern",
                                   std::make_shared<MenuAdapter>("bof3.modern", std::make_unique<ModernMenuUI>()),
                                   kMidPriority));
    REQUIRE(registry.register_impl(openbof::subsystem_slots::kBattleRules, "vanilla",
                                   std::make_shared<RulesAdapter>("vanilla", std::make_unique<VanillaRules>()),
                                   kLowPriority));
    REQUIRE(registry.register_impl(openbof::subsystem_slots::kBattleRules, "modern",
                                   std::make_shared<RulesAdapter>("modern", std::make_unique<ModernRules>()),
                                   kMidPriority));

    REQUIRE(registry.select(openbof::subsystem_slots::kUIBackend, "overlay"));
    CHECK(registry.resolve_as<UIBackendAdapter>(openbof::subsystem_slots::kUIBackend)->backend().backend_name() ==
          "native_overlay");
    REQUIRE(registry.select(openbof::subsystem_slots::kUIBackend, "rmlui"));
    CHECK(registry.resolve_as<UIBackendAdapter>(openbof::subsystem_slots::kUIBackend)->backend().backend_name() ==
          "rmlui");

    const MenuViewModel vm = build_menu_view_model(reg, roster);
    REQUIRE(registry.select(openbof::subsystem_slots::kUIMenu, "bof3.classic"));
    auto classic = registry.resolve_as<MenuAdapter>(openbof::subsystem_slots::kUIMenu);
    classic->menu().sync(vm);
    CHECK(classic->menu().style_name() == kClassicStyleName);
    REQUIRE(registry.select(openbof::subsystem_slots::kUIMenu, "bof3.modern"));
    auto modern_ui = registry.resolve_as<MenuAdapter>(openbof::subsystem_slots::kUIMenu);
    modern_ui->menu().sync(vm);
    CHECK(modern_ui->menu().style_name() == kModernStyleName);

    REQUIRE(registry.select(openbof::subsystem_slots::kBattleRules, "vanilla"));
    CHECK(registry.resolve_as<RulesAdapter>(openbof::subsystem_slots::kBattleRules)->rules().ruleset_name() ==
          kVanillaRulesetName);
    REQUIRE(registry.select(openbof::subsystem_slots::kBattleRules, "modern"));
    CHECK(registry.resolve_as<RulesAdapter>(openbof::subsystem_slots::kBattleRules)->rules().ruleset_name() ==
          kModernRulesetName);

    CHECK(snapshot_party_sha256(reg, roster) == baseline_hash);
}

TEST_CASE("scenario live_swap_and_save_v2: VisualRegistry fallback and DevOverlay isolation") {
    client::NotificationCenter notifications;
    client::VisualRegistry visuals;
    visuals.set_warning_callback([&notifications](StrView msg) {
        (void)notifications.push({client::NotificationSeverity::Warning, "visual.fallback"_id, "Visual Fallback", msg,
                                  kWarningTtlSec, kWarningPriority, true});
    });

    REQUIRE(visuals.register_backend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Sprite, "sprite", kSpriteFrameCount), kLowPriority));
    REQUIRE(visuals.register_backend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Rig2D, "rig2d", kRigFrameCount, kAssetMissingMesh),
        kMidPriority));
    REQUIRE(visuals.register_backend(
        std::make_shared<StubVisualBackend>(client::VisualKind::Mesh3D, "mesh3d", kMeshFrameCount, kAssetMissingMesh),
        kHighPriority));

    const std::array<client::VisualKind, 3> mesh_pref{client::VisualKind::Mesh3D, client::VisualKind::Rig2D,
                                                      client::VisualKind::Sprite};
    const auto mesh_ok = visuals.resolve_asset(kAssetValid, mesh_pref);
    REQUIRE(mesh_ok.has_value());
    CHECK((*mesh_ok)->kind() == client::VisualKind::Mesh3D);
    CHECK(visuals.sample_clip(kAssetValid, kClipIdle, kSamplePhase)->frame_count == kMeshFrameCount);
    const auto sock = visuals.socket_transform(kAssetValid, kSocketWeapon, kSamplePhase);
    REQUIRE(sock.has_value());
    CHECK(sock->position.x == doctest::Approx(static_cast<f32>(kMeshFrameCount)));

    const std::array<client::VisualKind, 1> sprite_pref{client::VisualKind::Sprite};
    CHECK((*visuals.resolve_asset(kAssetValid, sprite_pref))->kind() == client::VisualKind::Sprite);
    CHECK(visuals.sample_clip(kAssetValid, kClipIdle, kSamplePhase)->frame_count == kSpriteFrameCount);

    const auto fallback = visuals.resolve_asset(kAssetMissingMesh, mesh_pref);
    REQUIRE(fallback.has_value());
    CHECK((*fallback)->kind() == client::VisualKind::Sprite);
    CHECK(notifications.active_count() >= 1u);

    auto base_mount = io::make_memory_mount({{"config/ui.toml", make_bytes("theme = \"classic\"")}});
    auto dev_root = io::make_memory_mount({{"dev/config/ui.toml", make_bytes("theme = \"modern\"")}});
    REQUIRE(base_mount.has_value());
    REQUIRE(dev_root.has_value());

    io::vfs vfs_table;
    CHECK(vfs_table.add(*base_mount, kLowPriority) != 0u);
    CHECK(read_vfs_text(vfs_table, "config/ui.toml") == "theme = \"classic\"");

    io::DevOverlay overlay;
    REQUIRE(overlay.attach_from_root(vfs_table, *dev_root));
    CHECK(overlay.is_overridden(vfs_table, "config/ui.toml"));
    CHECK(read_vfs_text(vfs_table, "config/ui.toml") == "theme = \"modern\"");
    REQUIRE(overlay.detach(vfs_table));
    CHECK(!overlay.active());
    CHECK(read_vfs_text(vfs_table, "config/ui.toml") == "theme = \"classic\"");
}
