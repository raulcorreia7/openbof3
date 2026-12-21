#include <bof3/types.hpp>
#include <openbof3/modding/mod_loader.hpp>
#include <openbof3/modding/mod_runtime.hpp>
#include <openbof3/sdk/pack.hpp>

#include "fixtures/control_pack.hpp"
#include "sys/campaign_control.hpp"
#include "sys/campaign_data.hpp"
#include "sys/campaign_mods.hpp"

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <filesystem>
#include <fixtures/allocation_counter.hpp>
#include <fixtures/temporary_directory.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace bof3;
using namespace engine::sim;
using namespace openbof3::sdk::modding;
using openbof3::sdk::PackPlan;
using openbof3::sdk::PlannedPack;

using namespace fixtures::control;

std::vector<std::string> ids_of(const PackPlan& plan) {
    std::vector<std::string> ids;
    ids.reserve(plan.order.size());
    for (const PlannedPack& pack : plan.order) ids.push_back(pack.id);
    return ids;
}

std::expected<CampaignData, std::string> activate(std::span<const std::string> paths, SimWorld& world,
                                                  ModStateSnapshot state = {}, ModRuntime* previous = nullptr) {
    auto data = CampaignData::prepare(paths, world, std::move(state));
    if (data && data->control) {
        if (auto result = data->control->start_control(previous); !result) return std::unexpected(result.error());
    }
    return data;
}

constexpr std::string_view kRequiredTextures = "[dependencies]\n\"bof3.base\" = \"0.1.0\"\n";

} // namespace

TEST_CASE("CampaignData loads control-only packs in dependency order and restores a profile") {
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();
    const auto alpha = control_pack(root, "test.alpha", R"luau(
        local runs = tonumber(saves.get("runs")) or 0
        saves.set("runs", tostring(runs + 1))
        ui.int { id = "runs_seen", label = "Runs", min = 0, max = 100, step = 1, default = runs + 1 }
        ui.int { id = "volume", label = "Volume", min = 0, max = 10, step = 1, default = 2 }
    )luau",
                                    kRequiredTextures);
    const auto beta = control_pack(root, "test.beta", R"luau(
        saves.set("ready", "yes")
    )luau",
                                   R"([dependencies]
"bof3.base" = "0.1.0"
"test.alpha" = "1.0.0"
)");

    ModStateSnapshot profile;
    profile.saves.set("test.disabled", bytes_of("disabled"));
    profile.settings.push_back(ModSetting{"test.disabled", "keep", 42});
    profile.settings.push_back(ModSetting{"test.alpha", "volume", 7});

    const std::vector<std::string> paths{beta.string(), alpha.string()};
    auto loaded = activate(paths, world, profile);
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? std::string{} : loaded.error()));
    REQUIRE(loaded->control != nullptr);
    const auto order = ids_of(loaded->control->loader().plan());
    CHECK(order == std::vector<std::string>{"bof3.base", "test.alpha", "test.beta"});

    const ModStateSnapshot first = loaded->control->snapshot();
    CHECK(saved_text(first, "test.alpha").contains("runs"));
    CHECK(saved_text(first, "test.beta").contains("ready"));
    CHECK(saved_text(first, "test.disabled") == "disabled");
    const ModSetting* volume = find_setting(first.settings, "test.alpha", "volume");
    REQUIRE(volume != nullptr);
    CHECK(volume->value == 7);
    const ModSetting* kept = find_setting(first.settings, "test.disabled", "keep");
    REQUIRE(kept != nullptr);
    CHECK(kept->value == 42);
    const ModSetting* runs = find_setting(first.settings, "test.alpha", "runs_seen");
    REQUIRE(runs != nullptr);
    CHECK(runs->value == 1);

    ModStateSnapshot next = first;
    std::erase_if(next.settings, [](const ModSetting& setting) {
        return setting.mod_id == "test.alpha" && setting.id == "runs_seen";
    });
    auto reloaded = activate(paths, world, next, loaded->control.get());
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded.has_value() ? std::string{} : reloaded.error()));
    REQUIRE(reloaded->control != nullptr);
    CHECK(ids_of(reloaded->control->loader().plan()) == order);
    const ModStateSnapshot second = reloaded->control->snapshot();
    CHECK(saved_text(second, "test.disabled") == "disabled");
    const ModSetting* restored_runs = find_setting(second.settings, "test.alpha", "runs_seen");
    REQUIRE(restored_runs != nullptr);
    CHECK(restored_runs->value == 2);
    const ModSetting* restored_volume = find_setting(second.settings, "test.alpha", "volume");
    REQUIRE(restored_volume != nullptr);
    CHECK(restored_volume->value == 7);

    engine::sim::SimWorld fresh_world;
    auto fresh = activate(paths, fresh_world);
    REQUIRE_MESSAGE(fresh.has_value(), (fresh.has_value() ? std::string{} : fresh.error()));
    REQUIRE(fresh->control != nullptr);
    CHECK(ids_of(fresh->control->loader().plan()) == order);
    REQUIRE(fresh->control->options() != nullptr);
    REQUIRE(fresh->control->options()->rows().size() == 2u);
    CHECK(fresh->control->options()->rows()[0].value == 1);
    CHECK(fresh->control->options()->rows()[1].value == 2);
}

TEST_CASE("CampaignData rejects failed controls and validates before control activation") {
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();
    const auto alpha = control_pack(root, "test.alpha", R"luau(
        saves.set("stable", "yes")
    )luau",
                                    kRequiredTextures);
    auto active = activate(std::vector<std::string>{alpha.string()}, world);
    REQUIRE_MESSAGE(active.has_value(), (active.has_value() ? std::string{} : active.error()));
    REQUIRE(active->control != nullptr);
    const ModStateSnapshot before = active->control->snapshot();
    REQUIRE(active->control->loader().stage() == ModLoaderStage::Stage2Active);

    const auto broken = control_pack(root, "test.broken", R"luau(
        saves.set("partial", "yes")
        error("control-failed")
    )luau",
                                     kRequiredTextures);
    auto failed = activate(std::vector<std::string>{broken.string()}, world);
    REQUIRE_FALSE(failed.has_value());
    CHECK(failed.error().contains("control-failed"));
    CHECK(active->control->loader().stage() == ModLoaderStage::Stage2Active);
    CHECK(active->control->snapshot() == before);

    auto combined = activate(std::vector<std::string>{alpha.string(), broken.string()}, world);
    REQUIRE_FALSE(combined.has_value());
    CHECK(combined.error().contains("control-failed"));
    CHECK(active->control->loader().stage() == ModLoaderStage::Stage2Active);
    CHECK(active->control->snapshot() == before);

    const auto invalid = root / "test.invalid";
    write_text(invalid / "pack.toml", manifest("test.invalid", kRequiredTextures));
    write_text(invalid / "scripts/data.luau", R"(data.extend({{type = "other", id = "bad"}}))");
    write_text(invalid / "scripts/control.luau", R"(error("control-ran"))");
    auto rejected = activate(std::vector<std::string>{invalid.string()}, world);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().contains("unsupported campaign category"));
    CHECK_FALSE(rejected.error().contains("control-ran"));

    auto reloaded =
        active->control->loader().reload_control("test.alpha", R"luau(saves.set("stable", "reloaded"))luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded.has_value() ? std::string{} : reloaded.error().message));
    const ModStateSnapshot after_reload = active->control->snapshot();
    CHECK(saved_text(after_reload, "test.alpha").contains("reloaded"));
    auto failed_reload = active->control->loader().reload_control(
        "test.alpha", R"luau(saves.set("stable", "broken") error("reload-failed"))luau");
    REQUIRE_FALSE(failed_reload.has_value());
    CHECK(failed_reload.error().message.contains("reload-failed"));
    CHECK(active->control->loader().stage() == ModLoaderStage::Stage2Active);
    CHECK(active->control->snapshot() == after_reload);
}

TEST_CASE("CampaignData keeps data-only and texture loads without a live control world") {
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();

    auto plain = activate({}, world);
    REQUIRE_MESSAGE(plain.has_value(), (plain.has_value() ? std::string{} : plain.error()));
    CHECK(plain->control == nullptr);

    const auto labels = root / "test.labels";
    write_text(labels / "pack.toml", manifest("test.labels", kRequiredTextures));
    write_text(labels / "data/labels.toml", "[[menu_label]]\nid = \"command.quit\"\ntext = \"Exit\"\n");
    auto data_only = activate(std::vector<std::string>{labels.string()}, world);
    REQUIRE_MESSAGE(data_only.has_value(), (data_only.has_value() ? std::string{} : data_only.error()));
    CHECK(data_only->control == nullptr);
    CHECK(data_only->labels.get("command.quit") == "Exit");
    CHECK(data_only->textures.empty());

    constexpr char rgba[] = "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x08"
                            "\x00\x00\x00\x04\x08\x06\x00\x00\x00\xb3\xcd\x7e\xf0\x00\x00\x00\x12\x49\x44\x41"
                            "\x54\x78\x9c\x63\x70\x09\x4d\x13\xc0\x87\x19\x68\xaf\x00\x00\xc5\x6c\x21\xe1\x5e"
                            "\xc3\x33\x2b\x00\x00\x00\x00\x49\x45\x4e\x44\xae\x42\x60\x82";
    const auto art = root / "test.art";
    write_text(art / "pack.toml", manifest("test.art", kRequiredTextures));
    write_text(art / "media/render/2x1-230d92a9ad425289.png", std::string_view(rgba, sizeof(rgba) - 1));
    auto textured = activate(std::vector<std::string>{art.string()}, world);
    REQUIRE_MESSAGE(textured.has_value(), (textured.has_value() ? std::string{} : textured.error()));
    CHECK(textured->control == nullptr);
    REQUIRE(textured->textures.contains(2, 1));
    const std::array<u32, 2> native{0, 0x80112233};
    std::array<u32, 32> pixels{};
    CHECK(textured->textures.resolve(2, 1, native.data(), pixels.data()));

    const auto controls = control_pack(root, "test.controls", R"luau(
        saves.set("loaded", "yes")
    )luau",
                                       kRequiredTextures);
    auto combined = activate(std::vector<std::string>{art.string(), controls.string()}, world);
    REQUIRE_MESSAGE(combined.has_value(), (combined.has_value() ? std::string{} : combined.error()));
    REQUIRE(combined->control != nullptr);
    CHECK(combined->textures.contains(2, 1));
    CHECK(saved_text(combined->control->snapshot(), "test.controls").contains("loaded"));
}

TEST_CASE("CampaignData loads opt-in dialogue story packs and locale layers") {
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();
    const std::filesystem::path preview = std::filesystem::path{PACKS_DIR} / "dialogue_preview";

    auto data = activate(std::vector<std::string>{preview.string()}, world);
    REQUIRE_MESSAGE(data.has_value(), (data.has_value() ? std::string{} : data.error()));
    REQUIRE(data->dialogue.has_value());
    CHECK_EQ(data->dialogue->pack_id, "bof3.dialogue_preview");
    CHECK_EQ(data->dialogue->story.id, "camp_hearth");
    CHECK_EQ(data->dialogue->locale, "en");
    CHECK_EQ(data->dialogue->texts.find("camp.guide"), "Mira");

    const auto locale_pack = root / "test.locale";
    write_text(locale_pack / "pack.toml", manifest("test.locale", kRequiredTextures));
    write_text(locale_pack / "locales/en.toml", "[camp]\nguide = \"Mira Prime\"\n");
    auto overlaid = activate(std::vector<std::string>{preview.string(), locale_pack.string()}, world);
    REQUIRE_MESSAGE(overlaid.has_value(), (overlaid.has_value() ? std::string{} : overlaid.error()));
    REQUIRE(overlaid->dialogue.has_value());
    CHECK_EQ(overlaid->dialogue->texts.find("camp.guide"), "Mira Prime");
    CHECK_EQ(overlaid->dialogue->texts.find("camp.arrival"),
             "The campfire holds against the dark.\nStay and share the road.");

    const auto duplicate = root / "test.story2";
    write_text(duplicate / "pack.toml", manifest("test.story2", kRequiredTextures));
    write_text(duplicate / "dialogue.toml", R"toml(
version = 1
id = "second_story"
initial = "end"
[[nodes]]
id = "end"
kind = "end"
ending = "second.ending"
)toml");
    write_text(duplicate / "locales/en.toml", "second.ending = \"Second ending\"\n");
    auto rejected = activate(std::vector<std::string>{preview.string(), duplicate.string()}, world);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().find("multiple dialogue story packs selected") != std::string::npos);
}

TEST_CASE("CampaignMods publishes dirty state only and preserves prior blobs across controls") {
    engine::sim::SimWorld world;
    const fixtures::TemporaryDirectory temporary;
    const auto& root = temporary.path();
    const auto pack = control_pack(root, "test.live", R"luau(
        saves.set("boot", "yes")
        ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2,
                 on_change = function(v) saves.set("power", tostring(v)) end }
        ui.action { id = "ping", label = "Ping", on_press = function()
            saves.set("pinged", "yes")
            return "pong"
        end }
    )luau",
                                   kRequiredTextures);
    const std::vector<std::string> paths{pack.string()};

    ModStateSnapshot host;
    host.saves.set("test.prior", bytes_of("prior"));
    host.settings.push_back(ModSetting{"test.prior", "keep", 42});
    host.settings.push_back(ModSetting{"test.live", "power", 6});

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignMods mods;
    auto& ctx = world.registry().ctx();
    auto loaded = CampaignData::prepare(paths, world, mods.candidate_state(&host));
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? std::string{} : loaded.error()));
    REQUIRE(loaded->control != nullptr);
    REQUIRE(mods.commit(std::move(loaded->control), combat, encounters, ctx));
    REQUIRE(mods.runtime() != nullptr);
    REQUIRE(mods.options() != nullptr);
    REQUIRE(mods.options()->rows().size() == 2u);

    mods.publish_snapshot(host);
    CHECK_FALSE(mods.runtime()->dirty());
    CHECK(saved_text(host, "test.prior") == "prior");
    CHECK(saved_text(host, "test.live").contains("boot"));
    CHECK(find_setting(host.settings, "test.prior", "keep")->value == 42);
    CHECK(find_setting(host.settings, "test.live", "power")->value == 6);

    const auto live_blob = host.saves.get("test.live");
    REQUIRE(live_blob.has_value());
    const auto* live_data = live_blob->data();
    const auto* settings_data = host.settings.data();
    const usize settings_size = host.settings.size();
    fixtures::AllocationCounter steady_counter;
    for (int iteration = 0; iteration < 120; ++iteration) mods.publish_snapshot(host);
    const auto steady_allocs = steady_counter.finish();
    REQUIRE_MESSAGE(steady_allocs == 0u, "clean active controls allocated while publishing snapshots");
    CHECK(host.saves.get("test.live")->data() == live_data);
    CHECK(host.settings.data() == settings_data);
    CHECK(host.settings.size() == settings_size);

    REQUIRE(mods.options()->change(0, 9).has_value());
    CHECK(mods.runtime()->dirty());
    mods.publish_snapshot(host);
    CHECK_FALSE(mods.runtime()->dirty());
    CHECK(find_setting(host.settings, "test.live", "power")->value == 9);
    CHECK(saved_text(host, "test.prior") == "prior");

    auto action = mods.options()->change(1, 0);
    REQUIRE(action.has_value());
    CHECK(*action == "pong");
    CHECK(mods.runtime()->dirty());
    mods.publish_snapshot(host);
    CHECK_FALSE(mods.runtime()->dirty());
    CHECK(saved_text(host, "test.live").contains("pinged"));
    CHECK(saved_text(host, "test.prior") == "prior");

    const ModStateSnapshot before_failure = host;
    write_text(pack / "scripts/control.luau", R"luau(saves.set("partial", "yes") error("control-failed"))luau");
    auto broken = CampaignData::prepare(paths, world, mods.candidate_state(&host));
    REQUIRE(broken.has_value());
    auto rejected = mods.commit(std::move(broken->control), combat, encounters, ctx);
    REQUIRE_FALSE(rejected.has_value());
    CHECK(rejected.error().contains("control-failed"));
    CHECK(mods.active());
    mods.publish_snapshot(host);
    CHECK(host == before_failure);

    write_text(pack / "scripts/control.luau", R"luau(
        local runs = (tonumber(saves.get("runs")) or 0) + 1
        saves.set("runs", tostring(runs))
        ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2,
                 on_change = function(v) saves.set("power", tostring(v)) end }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
    )luau");
    auto replacement = CampaignData::prepare(paths, world, mods.candidate_state(&host));
    REQUIRE_MESSAGE(replacement.has_value(), (replacement.has_value() ? std::string{} : replacement.error()));
    REQUIRE(replacement->control != nullptr);
    REQUIRE(mods.commit(std::move(replacement->control), combat, encounters, ctx));
    CHECK(mods.runtime()->dirty());
    mods.publish_snapshot(host);
    CHECK_FALSE(mods.runtime()->dirty());
    CHECK(saved_text(host, "test.live").contains("runs"));
    CHECK(saved_text(host, "test.prior") == "prior");
    CHECK(find_setting(host.settings, "test.live", "power")->value == 9);
    CHECK(find_setting(host.settings, "test.prior", "keep")->value == 42);

    auto failed_reload = mods.runtime()->loader().reload_control(
        "test.live", R"luau(saves.set("partial_reload", "yes") error("reload-failed"))luau");
    REQUIRE_FALSE(failed_reload.has_value());
    CHECK(failed_reload.error().message.contains("reload-failed"));
    CHECK_FALSE(mods.runtime()->dirty());
    const ModStateSnapshot after_failed_reload = mods.candidate_state(&host);
    CHECK(saved_text(after_failed_reload, "test.live").contains("runs"));
    CHECK_FALSE(saved_text(after_failed_reload, "test.live").contains("partial_reload"));

    auto reloaded = mods.runtime()->loader().reload_control("test.live", R"luau(
        saves.set("reloaded", "yes")
        ui.int { id = "power", label = "Power", min = 0, max = 10, step = 1, default = 2 }
        ui.action { id = "ping", label = "Ping", on_press = function() return "pong" end }
    )luau");
    REQUIRE_MESSAGE(reloaded.has_value(), (reloaded.has_value() ? std::string{} : reloaded.error().message));
    CHECK(mods.runtime()->dirty());
    mods.publish_snapshot(host);
    CHECK_FALSE(mods.runtime()->dirty());
    CHECK(saved_text(host, "test.live").contains("reloaded"));
    CHECK(saved_text(host, "test.prior") == "prior");

    mods.release(ctx, &host);
    CHECK_FALSE(mods.active());
    CHECK(ctx.find<ModOptions>() == nullptr);
    CHECK(saved_text(host, "test.live").contains("reloaded"));
    CHECK(saved_text(host, "test.prior") == "prior");
    CHECK(find_setting(host.settings, "test.live", "power")->value == 9);
    CHECK(find_setting(host.settings, "test.prior", "keep")->value == 42);
}

TEST_CASE("CampaignData loads the astral catalog, options and damage rule uncapped") {
    engine::sim::SimWorld world;
    const std::vector<std::string> paths{std::string{PACKS_DIR "/astral"}};
    auto loaded = activate(paths, world);
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? std::string{} : loaded.error()));
    REQUIRE(loaded->control != nullptr);

    REQUIRE(loaded->catalog.masters.size() == 1u);
    const Master& master = loaded->catalog.masters.front();
    CHECK(master.id == "astral");
    CHECK(master.display_name() == "astral");
    CHECK(master.hp_mod == 10);
    CHECK(master.pwr_mod == 3);
    REQUIRE(master.milestones.size() == 1u);
    CHECK(master.milestones.front().level == 5);
    CHECK(master.milestones.front().skill == 9001);

    REQUIRE(loaded->catalog.dragon_genes.size() == 1u);
    const DragonGene* gene = loaded->catalog.find_dragon_gene("aurora");
    REQUIRE(gene != nullptr);
    CHECK(gene->display_name() == "aurora");
    CHECK(gene->hp_mult == doctest::Approx(2.5));
    CHECK(gene->pwr_mult == doctest::Approx(3.0));
    CHECK(loaded->catalog.find_master("missing") == nullptr);

    REQUIRE(loaded->catalog.party_members.size() == 6u);
    for (usize i = 0u; i < 6u; ++i) {
        const PartyMemberPrototype& member = loaded->catalog.party_members[i];
        CHECK(member.id == "star_" + std::to_string(i + 1u));
        REQUIRE(member.master.has_value());
        CHECK(*member.master == "astral");
        REQUIRE(member.level.has_value());
        CHECK(*member.level == (i == 0u ? 500 : 12));
        CHECK(member.exp == 0);
    }
    const PartyMemberPrototype* star_one = loaded->catalog.find_party_member("star_1");
    REQUIRE(star_one != nullptr);
    CHECK(star_one->level == 500);
    CHECK(star_one->level.value() > 255);

    auto* options = loaded->control->options();
    REQUIRE(options != nullptr);
    const auto index_of = [&](StrView id) {
        const auto& rows = options->rows();
        for (usize i = 0u; i < rows.size(); ++i) {
            if (StrView{rows[i].option.id} == id) return i;
        }
        FAIL("missing astral option " << id);
        return usize{};
    };
    const auto boost = index_of("boost");
    const auto power = index_of("power");
    const auto stance = index_of("stance");
    const auto extra = index_of("extra");
    const auto report = index_of("report");
    CHECK(options->rows()[boost].option.kind == LuauOptionKind::Toggle);
    CHECK(options->rows()[boost].value == 1);
    CHECK(options->rows()[power].option.kind == LuauOptionKind::Slider);
    CHECK(options->rows()[power].value == 2);
    CHECK(options->rows()[stance].option.kind == LuauOptionKind::Choice);
    CHECK(options->rows()[stance].value == 1);
    CHECK(options->rows()[extra].option.kind == LuauOptionKind::Integer);
    CHECK(options->rows()[report].option.kind == LuauOptionKind::Action);

    CombatFormulas combat{};
    EncounterPacing encounters{};
    CampaignControl control;
    control.bind(*loaded->control, combat, encounters);
    REQUIRE(control.combat_bound());
    CHECK(combat.normal_damage_modifier.modulate(10) == 20);

    REQUIRE(options->change(power, 3).has_value());
    CHECK(combat.normal_damage_modifier.modulate(10) == 30);
    REQUIRE(options->change(stance, 2).has_value());
    REQUIRE(options->change(extra, 5).has_value());
    CHECK(combat.normal_damage_modifier.modulate(10) == 35);
    auto reported = options->change(report, 0);
    REQUIRE(reported.has_value());
    CHECK(*reported == "Astral power x3");
    control.unbind();

    engine::sim::SimWorld duplicate_world;
    const std::vector<std::string> duplicates{paths.front(), paths.front()};
    auto duplicate = CampaignData::prepare(duplicates, duplicate_world);
    REQUIRE_FALSE(duplicate.has_value());
    CHECK(duplicate.error().contains("duplicate"));
}
