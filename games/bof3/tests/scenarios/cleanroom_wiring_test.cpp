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

    IntegrationUiSub(StrView id, std::shared_ptr<client::IUIBackend> backend) : id_(id), backend_(std::move(backend)) {}

    [[nodiscard]] core::StrID type_tag() const noexcept override { return kTypeTag; }
    [[nodiscard]] StrView impl_id() const noexcept override { return id_; }
    [[nodiscard]] std::shared_ptr<client::IUIBackend> backend() const noexcept { return backend_; }

private:
    Str id_;
    std::shared_ptr<client::IUIBackend> backend_;
};

class IntegrationVisualBackend final : public client::IVisualBackend {
public:
    IntegrationVisualBackend(client::VisualKind kind, StrView id, core::StrID reject = {})
        : kind_(kind), id_(id), reject_(reject) {}

    [[nodiscard]] client::VisualKind kind() const noexcept override { return kind_; }
    [[nodiscard]] StrView backend_id() const noexcept override { return id_; }
    [[nodiscard]] core::Expected<void, client::VisualError> load_asset(core::StrID asset_id) override {
        if (reject_ && asset_id == reject_) {
            return std::unexpected(client::VisualError::AssetLoadFailed);
        }
        return {};
    }
    [[nodiscard]] core::Expected<client::VisualClipSample, client::VisualError>
    sample_clip(core::StrID, core::StrID clip_id, f32 normalized_phase) const override {
        return client::VisualClipSample{clip_id, normalized_phase,
                                        client::sample_frame_index(normalized_phase, kStubFrames), kStubFrames};
    }
    [[nodiscard]] core::Expected<client::SocketTransform, client::VisualError>
    socket_transform(core::StrID, core::StrID, f32) const override {
        client::SocketTransform out{};
        out.position.y = static_cast<f32>(kStubFrames);
        return out;
    }

private:
    client::VisualKind kind_;
    Str id_;
    core::StrID reject_{};
};

std::vector<byte> to_bytes(StrView text) {
    std::vector<byte> out(text.size());
    std::memcpy(out.data(), text.data(), text.size());
    return out;
}

Str read_mount_text(const io::vfs& table, StrView path) {
    auto file = table.open(path);
    if (!file) {
        return {};
    }
    Str out(static_cast<usize>((*file)->size()), '\0');
    const auto read = (*file)->read_at(0u, std::as_writable_bytes(std::span(out)));
    return (read && *read == out.size()) ? out : Str{};
}

} // namespace

TEST_CASE("scenario cleanroom_wiring: all clean-room subsystems interoperate cleanly") {
    // 1. Parse unified TOML configuration via core::toml with io::DevOverlay override.
    auto base_mount = io::make_memory_mount({{"config/client.toml", to_bytes("theme = \"classic\"\nmax_party = 8\n")}});
    auto dev_mount =
        io::make_memory_mount({{"dev/config/client.toml", to_bytes("theme = \"modern\"\nmax_party = 8\n")}});
    REQUIRE(base_mount.has_value());
    REQUIRE(dev_mount.has_value());
    io::vfs vfs;
    CHECK(vfs.add(*base_mount, kUiPriorityLow) != 0u);
    io::DevOverlay dev_overlay;
    REQUIRE(dev_overlay.attach_from_root(vfs, *dev_mount));
    const auto parsed_toml = core::toml::parse_text(read_mount_text(vfs, "config/client.toml"));
    REQUIRE(parsed_toml.has_value());
    CHECK(parsed_toml->get_string("theme") == "modern");
    CHECK(parsed_toml->get_i64("max_party") == 8);
    REQUIRE(dev_overlay.detach(vfs));

    // 2. Wire SubsystemRegistry, IUIBackend, Bof3UISystem, FeedbackWorld, NotificationCenter, VisualRegistry.
    client::NotificationCenter notifications;
    client::VisualRegistry visuals;
    visuals.set_warning_callback([&notifications](StrView msg) {
        (void)notifications.push({client::NotificationSeverity::Warning, "visual.fallback"_id, "Fallback", msg,
                                  kNoticeTtlSec, kNoticePriority, true});
    });
    REQUIRE(visuals.register_backend(std::make_shared<IntegrationVisualBackend>(client::VisualKind::Sprite, "sprite"),
                                     kUiPriorityLow));
    REQUIRE(visuals.register_backend(
        std::make_shared<IntegrationVisualBackend>(client::VisualKind::Mesh3D, "mesh3d", kAssetFallback),
        kVisualPriorityHigh));

    const std::array<client::VisualKind, 2> pref{client::VisualKind::Mesh3D, client::VisualKind::Sprite};
    REQUIRE(visuals.resolve_asset(kAssetHero, pref).has_value());
    CHECK(visuals.sample_clip(kAssetHero, kClipWalk, kSamplePhase)->frame_count == kStubFrames);
    CHECK(visuals.socket_transform(kAssetHero, kSocketHand, kSamplePhase)->position.y ==
          doctest::Approx(static_cast<f32>(kStubFrames)));
    const auto fallback = visuals.resolve_asset(kAssetFallback, pref);
    REQUIRE(fallback.has_value());
    CHECK((*fallback)->kind() == client::VisualKind::Sprite);
    CHECK(notifications.active_count() == 1u);

    openbof::SubsystemRegistry subsystems;
    auto overlay_backend = std::make_shared<client::NativeOverlayBackend>();
    auto rmlui_backend = std::make_shared<client::RmlUiBackend>();
    REQUIRE(subsystems.register_impl(openbof::subsystem_slots::kUIBackend, "native_overlay",
                                     std::make_shared<IntegrationUiSub>("native_overlay", overlay_backend),
                                     kUiPriorityLow));
    REQUIRE(subsystems.register_impl(openbof::subsystem_slots::kUIBackend, "rmlui",
                                     std::make_shared<IntegrationUiSub>("rmlui", rmlui_backend), kUiPriorityHigh));
    REQUIRE(subsystems.select(openbof::subsystem_slots::kUIBackend, "rmlui"));

    bof3::ui::Bof3UISystem ui_system;
    ui_system.register_screen({bof3::ui::Bof3UIScreen::Title, "<rml><body>Title</body></rml>",
                               "schema = 1\nid = \"title\"\n[root]\nkind = \"panel\"\n"});
    ui_system.attach_backend(
        subsystems.resolve_as<IntegrationUiSub>(openbof::subsystem_slots::kUIBackend)->backend().get());
    ui_system.set_theme(bof3::ui::Bof3UITheme::Modern);
    REQUIRE(ui_system.set_active_screen(bof3::ui::Bof3UIScreen::Title));
    (void)ui_system.push_notification(
        {client::NotificationSeverity::Info, "ui.boot"_id, "Boot", "Ready", kNoticeTtlSec, kNoticePriority, true});
    (void)ui_system.sync_and_update(kFeedbackStepSec);
    core::VirtualArena ui_arena;
    client::ArenaUIDrawList draw_list{ui_arena};
    (void)ui_system.render({kViewportWidth, kViewportHeight, 1.0f, &draw_list});

    client::FeedbackWorld feedback;
    REQUIRE(feedback.trigger(client::BuiltinFeedbackCue::UIConfirm, kFeedbackDeviceId, kFeedbackGain));
    CHECK(feedback.active_count() == 1u);
    feedback.update(kFeedbackStepSec);

    // 3. Populate games/bof3/systems/, serialize diagnostics via core::json, round-trip SaveEnvelope v2.
    entt::registry reg;
    register_stat_reactors(reg);
    PartyRoster roster;
    const entt::entity hero = reg.create();
    reg.emplace<BaseAttributes>(hero, BaseAttributes{.max_hp = kBaseHp, .max_ap = kBaseAp, .power = kBasePower});
    reg.emplace<Vitals>(hero, Vitals{kBaseHp, kBaseAp, 0.0, kDefaultAtbThreshold});
    reg.emplace<IsAlly>(hero);
    REQUIRE(add_party_member(roster, hero, true));
    CHECK(resolve_dirty_stats(reg) == 1u);

    Inventory inv{};
    inv.currency = kStartingCurrency;
    CHECK(add_stack(inv, "herb"_id, kHerbQuantity) == kHerbQuantity);
    const MenuViewModel vm = build_menu_view_model(reg, roster, &inv);
    CHECK(vm.party_cards.size() == 1u);
    CHECK(vm.currency == kStartingCurrency);

    core::json::Writer writer;
    writer.begin_object()
        .key("theme")
        .value(*parsed_toml->get_string("theme"))
        .key("backend")
        .value(ui_system.backend()->backend_name())
        .key("currency")
        .value(vm.currency)
        .key("power")
        .value(reg.get<ResolvedAttributes>(hero).power)
        .end_object();
    const auto parsed_json = core::json::parse_text(writer.view());
    REQUIRE(parsed_json.has_value());
    CHECK(parsed_json->find("theme")->as_string() == "modern");
    CHECK(parsed_json->find("backend")->as_string() == "rmlui");
    CHECK(parsed_json->find("currency")->as_i64() == kStartingCurrency);
    CHECK(parsed_json->find("power")->as_i64() == kBasePower);

    sim::SaveEnvelope env{};
    env.records.push_back({"bof3.snapshot", kSaveTagIntegration, to_bytes(writer.view())});
    const auto encoded = sim::encode_save_v2(env);
    REQUIRE(encoded.has_value());
    const auto decoded = sim::decode_save_v2(*encoded);
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->records.size() == 1u);
    CHECK(decoded->records[0].type_tag == kSaveTagIntegration);
    CHECK(core::sha256_hex(decoded->records[0].payload) == core::sha256_hex(to_bytes(writer.view())));
}
