#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/battle.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/systems/ui_contracts.hpp>
#include <bof3/ui/bof3_ui_system.hpp>
#include <engine/base/arena.hpp>
#include <engine/base/io/dev_overlay.hpp>
#include <engine/base/io/json.hpp>
#include <engine/base/io/toml.hpp>
#include <engine/base/sha256.hpp>
#include <engine/client/feedback_world.hpp>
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

constexpr i64 kBaseHp = 640;
constexpr i64 kBaseAp = 120;
constexpr i64 kBasePower = 88;
constexpr u32 kSaveTagIntegration = 0x42344231u;
constexpr u32 kStubFrames = 12u;
constexpr f32 kFeedbackStepSec = 0.05f;
constexpr f32 kNoticeTtlSec = 2.0f;
constexpr u8 kNoticePriority = 2u;
constexpr i32 kUiPriorityLow = 10;
constexpr i32 kUiPriorityHigh = 20;
constexpr i32 kVisualPriorityHigh = 30;
constexpr f32 kSamplePhase = 0.5f;
constexpr f32 kViewportWidth = 1280.0f;
constexpr f32 kViewportHeight = 720.0f;
constexpr i64 kStartingCurrency = 25000;
constexpr i64 kHerbQuantity = 12;
constexpr u32 kFeedbackDeviceId = 0u;
constexpr f32 kFeedbackGain = 0.9f;
constexpr core::StrID kUiSubsystemTag{"integration.ui_backend"};
constexpr core::StrID kAssetHero{"char.ryu"};
constexpr core::StrID kAssetFallback{"char.missing"};
constexpr core::StrID kClipWalk{"walk"};
constexpr core::StrID kSocketHand{"hand_r"};

class IntegrationUiSub final : public openbof::ISubsystem {
public:
    static constexpr core::StrID kTypeTag = kUiSubsystemTag;

    IntegrationUiSub(StrView id, std::shared_ptr<client::IUIBackend> backend)
        : m_id(id), m_backend(std::move(backend)) {}

    [[nodiscard]] core::StrID TypeTag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView ImplId() const noexcept override { return m_id; }
    [[nodiscard]] std::shared_ptr<client::IUIBackend> Backend() const noexcept { return m_backend; }

private:
    Str m_id;
    std::shared_ptr<client::IUIBackend> m_backend;
};

class IntegrationVisualBackend final : public client::IVisualBackend {
public:
    IntegrationVisualBackend(client::VisualKind kind, StrView id, core::StrID reject = {})
        : m_kind(kind), m_id(id), m_reject(reject) {}

    [[nodiscard]] client::VisualKind Kind() const noexcept override { return m_kind; }
    [[nodiscard]] StrView BackendId() const noexcept override { return m_id; }
    [[nodiscard]] core::Expected<void, client::VisualError> LoadAsset(core::StrID asset_id) override {
        if (m_reject && asset_id == m_reject) {
            return std::unexpected(client::VisualError::AssetLoadFailed);
        }
        return {};
    }
    [[nodiscard]] core::Expected<client::VisualClipSample, client::VisualError>
    SampleClip(core::StrID, core::StrID clip_id, f32 normalized_phase) const override {
        return client::VisualClipSample{clip_id, normalized_phase,
                                        client::SampleFrameIndex(normalized_phase, kStubFrames), kStubFrames};
    }
    [[nodiscard]] core::Expected<client::SocketTransform, client::VisualError> SampleSocket(core::StrID, core::StrID,
                                                                                            f32) const override {
        client::SocketTransform out{};
        out.position.y = static_cast<f32>(kStubFrames);
        return out;
    }

private:
    client::VisualKind m_kind;
    Str m_id;
    core::StrID m_reject{};
};

std::vector<byte> ToBytes(StrView text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

Str ReadMountText(const io::Vfs& table, StrView path) {
    auto file = table.Open(path);
    if (!file) {
        return {};
    }
    Str out(static_cast<usize>((*file)->size()), '\0');
    const auto read = (*file)->ReadAt(0u, std::as_writable_bytes(std::span(out)));
    return (read && *read == out.size()) ? out : Str{};
}

} // namespace

TEST_CASE("scenario cleanroom_wiring: all clean-room subsystems interoperate cleanly") {
    // 1. Parse unified TOML configuration via core::toml with io::DevOverlay override.
    auto base_mount = io::MakeMemoryMount({{"config/client.toml", ToBytes("theme = \"classic\"\nmax_party = 8\n")}});
    auto dev_mount = io::MakeMemoryMount({{"dev/config/client.toml", ToBytes("theme = \"modern\"\nmax_party = 8\n")}});
    REQUIRE(base_mount.has_value());
    REQUIRE(dev_mount.has_value());
    io::Vfs vfs;
    CHECK(vfs.Add(*base_mount, kUiPriorityLow) != 0u);
    io::DevOverlay dev_overlay;
    REQUIRE(dev_overlay.AttachFromRoot(vfs, *dev_mount));
    const auto parsed_toml = core::toml::ParseText(ReadMountText(vfs, "config/client.toml"));
    REQUIRE(parsed_toml.has_value());
    CHECK(parsed_toml->GetString("theme") == "modern");
    CHECK(parsed_toml->GetI64("max_party") == 8);
    REQUIRE(dev_overlay.Detach(vfs));

    // 2. Wire SubsystemRegistry, IUIBackend, Bof3UISystem, FeedbackWorld, NotificationCenter, VisualRegistry.
    client::NotificationCenter notifications;
    client::VisualRegistry visuals;
    visuals.SetWarningCallback([&notifications](StrView msg) {
        (void)notifications.Push({client::NotificationSeverity::Warning, "visual.fallback"_id, "Fallback", msg,
                                  kNoticeTtlSec, kNoticePriority, true});
    });
    REQUIRE(visuals.RegisterBackend(std::make_shared<IntegrationVisualBackend>(client::VisualKind::Sprite, "sprite"),
                                    kUiPriorityLow));
    REQUIRE(visuals.RegisterBackend(
        std::make_shared<IntegrationVisualBackend>(client::VisualKind::Mesh3D, "mesh3d", kAssetFallback),
        kVisualPriorityHigh));

    const std::array<client::VisualKind, 2> pref{client::VisualKind::Mesh3D, client::VisualKind::Sprite};
    REQUIRE(visuals.ResolveAsset(kAssetHero, pref).has_value());
    CHECK(visuals.SampleClip(kAssetHero, kClipWalk, kSamplePhase)->frame_count == kStubFrames);
    CHECK(visuals.SampleSocket(kAssetHero, kSocketHand, kSamplePhase)->position.y ==
          doctest::Approx(static_cast<f32>(kStubFrames)));
    const auto fallback = visuals.ResolveAsset(kAssetFallback, pref);
    REQUIRE(fallback.has_value());
    CHECK((*fallback)->Kind() == client::VisualKind::Sprite);
    CHECK(notifications.ActiveCount() == 1u);

    openbof::SubsystemRegistry subsystems;
    auto overlay_backend = std::make_shared<client::NativeOverlayBackend>();
    auto rmlui_backend = std::make_shared<client::RmlUiBackend>();
    REQUIRE(subsystems.RegisterImpl(openbof::subsystem_slots::kUIBackend, "native_overlay",
                                    std::make_shared<IntegrationUiSub>("native_overlay", overlay_backend),
                                    kUiPriorityLow));
    REQUIRE(subsystems.RegisterImpl(openbof::subsystem_slots::kUIBackend, "rmlui",
                                    std::make_shared<IntegrationUiSub>("rmlui", rmlui_backend), kUiPriorityHigh));
    REQUIRE(subsystems.Select(openbof::subsystem_slots::kUIBackend, "rmlui"));

    bof3::ui::Bof3UISystem ui_system;
    ui_system.RegisterScreen({bof3::ui::Bof3UIScreen::Title, "<rml><body>Title</body></rml>",
                              "schema = 1\nid = \"title\"\n[root]\nkind = \"panel\"\n"});
    ui_system.AttachBackend(
        subsystems.ResolveAs<IntegrationUiSub>(openbof::subsystem_slots::kUIBackend)->Backend().get());
    ui_system.SetTheme(bof3::ui::Bof3UITheme::Modern);
    REQUIRE(ui_system.SetActiveScreen(bof3::ui::Bof3UIScreen::Title));
    (void)ui_system.PushNotification(
        {client::NotificationSeverity::Info, "ui.boot"_id, "Boot", "Ready", kNoticeTtlSec, kNoticePriority, true});
    (void)ui_system.SyncAndUpdate(kFeedbackStepSec);
    core::VirtualArena ui_arena;
    client::ArenaUIDrawList draw_list{ui_arena};
    (void)ui_system.Render({kViewportWidth, kViewportHeight, 1.0f, &draw_list});

    client::FeedbackWorld feedback;
    REQUIRE(feedback.Trigger(client::BuiltinFeedbackCue::UIConfirm, kFeedbackDeviceId, kFeedbackGain));
    CHECK(feedback.ActiveCount() == 1u);
    feedback.Update(kFeedbackStepSec);

    // 3. Populate games/bof3/systems/, serialize diagnostics via core::json, round-trip SaveEnvelope v2.
    entt::registry reg;
    RegisterStatReactors(reg);
    PartyRoster roster;
    const entt::entity hero = reg.create();
    reg.emplace<BaseAttributes>(hero, BaseAttributes{.max_hp = kBaseHp, .max_ap = kBaseAp, .power = kBasePower});
    reg.emplace<Vitals>(hero, Vitals{kBaseHp, kBaseAp, 0.0, kDefaultAtbThreshold});
    reg.emplace<IsAlly>(hero);
    REQUIRE(AddPartyMember(roster, hero, true));
    CHECK(ResolveDirtyStats(reg) == 1u);

    Inventory inv{};
    inv.currency = kStartingCurrency;
    CHECK(AddStack(inv, "herb"_id, kHerbQuantity) == kHerbQuantity);
    const MenuViewModel vm = BuildMenuViewModel(reg, roster, &inv);
    CHECK(vm.party_cards.size() == 1u);
    CHECK(vm.currency == kStartingCurrency);

    core::json::Writer writer;
    writer.BeginObject()
        .Key("theme")
        .value(*parsed_toml->GetString("theme"))
        .Key("backend")
        .value(ui_system.Backend()->BackendName())
        .Key("currency")
        .value(vm.currency)
        .Key("power")
        .value(reg.get<ResolvedAttributes>(hero).power)
        .EndObject();
    const auto parsed_json = core::json::ParseText(writer.View());
    REQUIRE(parsed_json.has_value());
    CHECK(parsed_json->find("theme")->AsString() == "modern");
    CHECK(parsed_json->find("backend")->AsString() == "rmlui");
    CHECK(parsed_json->find("currency")->AsI64() == kStartingCurrency);
    CHECK(parsed_json->find("power")->AsI64() == kBasePower);

    sim::SaveEnvelope env{};
    env.records.push_back({"bof3.snapshot", kSaveTagIntegration, ToBytes(writer.View())});
    const auto encoded = sim::EncodeSaveV2(env);
    REQUIRE(encoded.has_value());
    const auto decoded = sim::DecodeSaveV2(*encoded);
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->records.size() == 1u);
    CHECK(decoded->records[0].type_tag == kSaveTagIntegration);
    CHECK(core::Sha256Hex(decoded->records[0].payload) == core::Sha256Hex(ToBytes(writer.View())));
}
