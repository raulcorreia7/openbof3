#include <openbof/modding/subsystem_registry.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace openbof;
using namespace core::literals;

struct FakeRules final : ISubsystem {
    static constexpr StrID kTypeTag = "test.rules"_id;

    Str id;
    i32 value = 0;
    bool is_available = true;

    FakeRules(StrView name, i32 val, bool avail = true) : id(name), value(val), is_available(avail) {}

    StrID type_tag() const noexcept override { return kTypeTag; }
    StrView impl_id() const noexcept override { return id; }
    bool available() const noexcept override { return is_available; }
};

struct FakeAudio final : ISubsystem {
    static constexpr StrID kTypeTag = "test.audio"_id;

    Str id;
    explicit FakeAudio(StrView name) : id(name) {}

    StrID type_tag() const noexcept override { return kTypeTag; }
    StrView impl_id() const noexcept override { return id; }
};

} // namespace

TEST_CASE("subsystem_registry validates fixed and parameterized slots") {
    CHECK(is_valid_subsystem_slot(subsystem_slots::kUIBackend));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kUIHud));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kUIMenu));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kBattleRules));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kRenderPostFX));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kAudioMixer));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kClientFeedback));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kClientNotifications));
    CHECK(is_valid_subsystem_slot(subsystem_slots::kGameMode));

    CHECK(is_valid_subsystem_slot("area.000"));
    CHECK(is_valid_subsystem_slot("area.142"));
    CHECK(is_valid_subsystem_slot("chapter.01"));
    CHECK(is_valid_subsystem_slot("chapter.99"));
    CHECK(is_valid_subsystem_slot("boss.007"));
    CHECK(is_valid_subsystem_slot("magic.999"));

    CHECK_FALSE(is_valid_subsystem_slot(""));
    CHECK_FALSE(is_valid_subsystem_slot("unknown.slot"));
    CHECK_FALSE(is_valid_subsystem_slot("area.12"));
    CHECK_FALSE(is_valid_subsystem_slot("area.1234"));
    CHECK_FALSE(is_valid_subsystem_slot("area.01a"));
    CHECK_FALSE(is_valid_subsystem_slot("chapter.1"));
    CHECK_FALSE(is_valid_subsystem_slot("chapter.001"));
    CHECK_FALSE(is_valid_subsystem_slot("boss.9"));
    CHECK_FALSE(is_valid_subsystem_slot("magic.1000"));

    const auto area = format_area_slot(7u);
    REQUIRE(area.has_value());
    CHECK(*area == "area.007");
    CHECK(format_area_slot(1000u) == std::unexpected(SubsystemError::InvalidSlot));

    const auto chapter = format_chapter_slot(3u);
    REQUIRE(chapter.has_value());
    CHECK(*chapter == "chapter.03");
    CHECK(format_chapter_slot(100u) == std::unexpected(SubsystemError::InvalidSlot));

    const auto boss = format_boss_slot(42u);
    REQUIRE(boss.has_value());
    CHECK(*boss == "boss.042");

    const auto magic = format_magic_slot(255u);
    REQUIRE(magic.has_value());
    CHECK(*magic == "magic.255");
}

TEST_CASE("subsystem_registry orders by priority desc and registration order asc") {
    SubsystemRegistry reg;
    auto first = std::make_shared<FakeRules>("first", 1);
    auto second = std::make_shared<FakeRules>("second", 2);
    auto higher = std::make_shared<FakeRules>("higher", 3);

    REQUIRE(reg.register_impl(subsystem_slots::kBattleRules, "first", first, 10).has_value());
    REQUIRE(reg.register_impl(subsystem_slots::kBattleRules, "second", second, 10).has_value());
    REQUIRE(reg.register_impl(subsystem_slots::kBattleRules, "higher", higher, 20).has_value());

    const auto resolved = reg.resolve_as<FakeRules>(subsystem_slots::kBattleRules);
    REQUIRE(resolved != nullptr);
    CHECK(resolved->value == 3);

    const auto entries = reg.list(subsystem_slots::kBattleRules);
    REQUIRE(entries.size() == 3u);
    CHECK(entries[0].impl_id == "higher");
    CHECK(entries[1].impl_id == "first");
    CHECK(entries[2].impl_id == "second");
    CHECK(entries[1].registration_order < entries[2].registration_order);

    REQUIRE(reg.unregister_impl(subsystem_slots::kBattleRules, "higher"));
    const auto tie_winner = reg.resolve_as<FakeRules>(subsystem_slots::kBattleRules);
    REQUIRE(tie_winner != nullptr);
    CHECK(tie_winner->id == "first");
}

TEST_CASE("subsystem_registry handles explicit selection and availability fallback") {
    SubsystemRegistry reg;
    auto base = std::make_shared<FakeRules>("base", 10, true);
    auto alt = std::make_shared<FakeRules>("alt", 20, true);

    REQUIRE(reg.register_impl("area.001", "base", base, 100).has_value());
    REQUIRE(reg.register_impl("area.001", "alt", alt, 1).has_value());

    REQUIRE(reg.select("area.001", "alt").has_value());
    auto active = reg.resolve_as<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "alt");

    // Selected impl becomes unavailable: gracefully falls back to base.
    alt->is_available = false;
    active = reg.resolve_as<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "base");

    // When available again, explicit selection resumes.
    alt->is_available = true;
    active = reg.resolve_as<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "alt");

    // Unregistering selected impl falls back cleanly to base.
    CHECK(reg.unregister_impl("area.001", "alt"));
    active = reg.resolve_as<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "base");

    // All unavailable yields nullptr.
    base->is_available = false;
    CHECK(reg.resolve("area.001") == nullptr);
}

TEST_CASE("subsystem_registry rejects errors and checks type tags safely") {
    SubsystemRegistry reg;
    auto rules = std::make_shared<FakeRules>("rules", 99);

    CHECK(reg.register_impl("bad.slot", "rules", rules) == std::unexpected(SubsystemError::InvalidSlot));
    CHECK(reg.register_impl(subsystem_slots::kGameMode, "", rules) == std::unexpected(SubsystemError::EmptyImplID));
    CHECK(reg.register_impl(subsystem_slots::kGameMode, "null", nullptr) ==
          std::unexpected(SubsystemError::Unavailable));
    REQUIRE(reg.register_impl(subsystem_slots::kGameMode, "rules", rules).has_value());
    CHECK(reg.register_impl(subsystem_slots::kGameMode, "rules", rules) ==
          std::unexpected(SubsystemError::DuplicateImpl));

    CHECK(reg.select(subsystem_slots::kGameMode, "missing") == std::unexpected(SubsystemError::NotFound));
    CHECK(reg.select("bad.slot", "rules") == std::unexpected(SubsystemError::InvalidSlot));

    // Type mismatch returns nullptr instead of unsafe cast.
    CHECK(reg.resolve_as<FakeAudio>(subsystem_slots::kGameMode) == nullptr);
    const auto typed = reg.resolve_as<FakeRules>(subsystem_slots::kGameMode);
    REQUIRE(typed != nullptr);
    CHECK(typed->value == 99);

    REQUIRE(reg.register_impl("boss.001", "b", std::make_shared<FakeAudio>("b")).has_value());
    REQUIRE(reg.register_impl("area.010", "a", std::make_shared<FakeAudio>("a")).has_value());
    const std::vector<Str> expected_slots{"area.010", "boss.001", "game.mode"};
    CHECK(reg.list_slots() == expected_slots);
}
