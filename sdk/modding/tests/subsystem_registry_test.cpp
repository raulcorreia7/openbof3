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

    StrID TypeTag() const noexcept override { return kTypeTag; }
    StrView ImplId() const noexcept override { return id; }
    bool Available() const noexcept override { return is_available; }
};

struct FakeAudio final : ISubsystem {
    static constexpr StrID kTypeTag = "test.audio"_id;

    Str id;
    explicit FakeAudio(StrView name) : id(name) {}

    StrID TypeTag() const noexcept override { return kTypeTag; }
    StrView ImplId() const noexcept override { return id; }
};

} // namespace

TEST_CASE("subsystem_registry validates fixed and parameterized slots") {
    CHECK(IsValidSubsystemSlot(subsystem_slots::kUIBackend));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kUIHud));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kUIMenu));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kBattleRules));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kRenderPostFX));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kAudioMixer));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kClientFeedback));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kClientNotifications));
    CHECK(IsValidSubsystemSlot(subsystem_slots::kGameMode));

    CHECK(IsValidSubsystemSlot("area.000"));
    CHECK(IsValidSubsystemSlot("area.142"));
    CHECK(IsValidSubsystemSlot("chapter.01"));
    CHECK(IsValidSubsystemSlot("chapter.99"));
    CHECK(IsValidSubsystemSlot("boss.007"));
    CHECK(IsValidSubsystemSlot("magic.999"));

    CHECK_FALSE(IsValidBuiltinSubsystemSlot("unknown.slot"));
    CHECK(IsValidCustomSubsystemSlot("mod.custom_slot"));
    CHECK(IsValidCustomSubsystemSlot("combat.affix_engine.v2"));
    CHECK(IsValidSubsystemSlot("mod.custom_slot"));
    CHECK_FALSE(IsValidCustomSubsystemSlot(subsystem_slots::kBattleRules));
    CHECK_FALSE(IsValidCustomSubsystemSlot("area.12"));
    CHECK_FALSE(IsValidCustomSubsystemSlot("noslot"));
    CHECK_FALSE(IsValidCustomSubsystemSlot(".leading"));
    CHECK_FALSE(IsValidCustomSubsystemSlot("trailing."));
    CHECK_FALSE(IsValidCustomSubsystemSlot("bad..slot"));
    CHECK_FALSE(IsValidCustomSubsystemSlot("Bad.Slot"));

    CHECK_FALSE(IsValidSubsystemSlot(""));
    CHECK_FALSE(IsValidSubsystemSlot("bad..slot"));
    CHECK_FALSE(IsValidSubsystemSlot("area.12"));
    CHECK_FALSE(IsValidSubsystemSlot("area.1234"));
    CHECK_FALSE(IsValidSubsystemSlot("area.01a"));
    CHECK_FALSE(IsValidSubsystemSlot("chapter.1"));
    CHECK_FALSE(IsValidSubsystemSlot("chapter.001"));
    CHECK_FALSE(IsValidSubsystemSlot("boss.9"));
    CHECK_FALSE(IsValidSubsystemSlot("magic.1000"));

    const auto area = FormatAreaSlot(7u);
    REQUIRE(area.has_value());
    CHECK(*area == "area.007");
    CHECK(FormatAreaSlot(1000u) == std::unexpected(SubsystemError::InvalidSlot));

    const auto chapter = FormatChapterSlot(3u);
    REQUIRE(chapter.has_value());
    CHECK(*chapter == "chapter.03");
    CHECK(FormatChapterSlot(100u) == std::unexpected(SubsystemError::InvalidSlot));

    const auto boss = FormatBossSlot(42u);
    REQUIRE(boss.has_value());
    CHECK(*boss == "boss.042");

    const auto magic = FormatMagicSlot(255u);
    REQUIRE(magic.has_value());
    CHECK(*magic == "magic.255");
}

TEST_CASE("subsystem_registry orders by priority desc and registration order asc") {
    SubsystemRegistry reg;
    auto first = std::make_shared<FakeRules>("first", 1);
    auto second = std::make_shared<FakeRules>("second", 2);
    auto higher = std::make_shared<FakeRules>("higher", 3);

    REQUIRE(reg.RegisterImpl(subsystem_slots::kBattleRules, "first", first, 10).has_value());
    REQUIRE(reg.RegisterImpl(subsystem_slots::kBattleRules, "second", second, 10).has_value());
    REQUIRE(reg.RegisterImpl(subsystem_slots::kBattleRules, "higher", higher, 20).has_value());

    const auto resolved = reg.ResolveAs<FakeRules>(subsystem_slots::kBattleRules);
    REQUIRE(resolved != nullptr);
    CHECK(resolved->value == 3);

    const auto entries = reg.List(subsystem_slots::kBattleRules);
    REQUIRE(entries.size() == 3u);
    CHECK(entries[0].impl_id == "higher");
    CHECK(entries[1].impl_id == "first");
    CHECK(entries[2].impl_id == "second");
    CHECK(entries[1].registration_order < entries[2].registration_order);

    REQUIRE(reg.UnregisterImpl(subsystem_slots::kBattleRules, "higher"));
    const auto tie_winner = reg.ResolveAs<FakeRules>(subsystem_slots::kBattleRules);
    REQUIRE(tie_winner != nullptr);
    CHECK(tie_winner->id == "first");
}

TEST_CASE("subsystem_registry handles explicit selection and availability fallback") {
    SubsystemRegistry reg;
    auto base = std::make_shared<FakeRules>("base", 10, true);
    auto alt = std::make_shared<FakeRules>("alt", 20, true);

    REQUIRE(reg.RegisterImpl("area.001", "base", base, 100).has_value());
    REQUIRE(reg.RegisterImpl("area.001", "alt", alt, 1).has_value());

    REQUIRE(reg.Select("area.001", "alt").has_value());
    auto active = reg.ResolveAs<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "alt");

    // Selected impl becomes unavailable: gracefully falls back to base.
    alt->is_available = false;
    active = reg.ResolveAs<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "base");

    // When available again, explicit selection resumes.
    alt->is_available = true;
    active = reg.ResolveAs<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "alt");

    // Unregistering selected impl falls back cleanly to base.
    CHECK(reg.UnregisterImpl("area.001", "alt"));
    active = reg.ResolveAs<FakeRules>("area.001");
    REQUIRE(active != nullptr);
    CHECK(active->id == "base");

    // All unavailable yields nullptr.
    base->is_available = false;
    CHECK(reg.Resolve("area.001") == nullptr);
}

TEST_CASE("subsystem_registry rejects errors and checks type tags safely") {
    SubsystemRegistry reg;
    auto rules = std::make_shared<FakeRules>("rules", 99);

    CHECK(reg.RegisterImpl("bad..slot", "rules", rules) == std::unexpected(SubsystemError::InvalidSlot));
    CHECK(reg.RegisterImpl(subsystem_slots::kGameMode, "", rules) == std::unexpected(SubsystemError::EmptyImplID));
    CHECK(reg.RegisterImpl(subsystem_slots::kGameMode, "null", nullptr) ==
          std::unexpected(SubsystemError::Unavailable));
    REQUIRE(reg.RegisterImpl(subsystem_slots::kGameMode, "rules", rules).has_value());
    CHECK(reg.RegisterImpl(subsystem_slots::kGameMode, "rules", rules) ==
          std::unexpected(SubsystemError::DuplicateImpl));

    CHECK(reg.Select(subsystem_slots::kGameMode, "missing") == std::unexpected(SubsystemError::NotFound));
    CHECK(reg.Select("bad..slot", "rules") == std::unexpected(SubsystemError::InvalidSlot));

    // Type mismatch returns nullptr instead of unsafe cast.
    CHECK(reg.ResolveAs<FakeAudio>(subsystem_slots::kGameMode) == nullptr);
    const auto typed = reg.ResolveAs<FakeRules>(subsystem_slots::kGameMode);
    REQUIRE(typed != nullptr);
    CHECK(typed->value == 99);

    REQUIRE(reg.RegisterImpl("boss.001", "b", std::make_shared<FakeAudio>("b")).has_value());
    REQUIRE(reg.RegisterImpl("area.010", "a", std::make_shared<FakeAudio>("a")).has_value());
    const std::vector<Str> expected_slots{"area.010", "boss.001", "game.mode"};
    CHECK(reg.ListSlots() == expected_slots);
}

TEST_CASE("subsystem_registry supports open custom slots and deterministic ResolveChain") {
    SubsystemRegistry reg;
    constexpr StrView kSlot = "mod.ai.planner";
    auto base = std::make_shared<FakeRules>("base", 1, true);
    auto mid_a = std::make_shared<FakeRules>("mid_a", 2, true);
    auto mid_b = std::make_shared<FakeRules>("mid_b", 3, true);
    auto disabled = std::make_shared<FakeRules>("disabled", 4, false);
    auto override_low = std::make_shared<FakeRules>("override_low", 5, true);

    REQUIRE(reg.RegisterImpl(kSlot, "base", base, 0).has_value());
    REQUIRE(reg.RegisterImpl(kSlot, "mid_a", mid_a, 10).has_value());
    REQUIRE(reg.RegisterImpl(kSlot, "mid_b", mid_b, 10).has_value());
    REQUIRE(reg.RegisterImpl(kSlot, "disabled", disabled, 50).has_value());
    REQUIRE(reg.RegisterImpl(kSlot, "override_low", override_low, -5).has_value());
    REQUIRE(reg.RegisterImpl(kSlot, "audio_other", std::make_shared<FakeAudio>("audio"), 100).has_value());

    REQUIRE(reg.Select(kSlot, "override_low").has_value());

    const auto chain = reg.ResolveChain(kSlot);
    REQUIRE(chain.size() == 5u);
    CHECK(chain[0]->ImplId() == "override_low");
    CHECK(chain[1]->ImplId() == "audio");
    CHECK(chain[2]->ImplId() == "mid_a");
    CHECK(chain[3]->ImplId() == "mid_b");
    CHECK(chain[4]->ImplId() == "base");

    const auto typed_chain = reg.ResolveChainAs<FakeRules>(kSlot);
    REQUIRE(typed_chain.size() == 4u);
    CHECK(typed_chain[0]->id == "override_low");
    CHECK(typed_chain[1]->id == "mid_a");
    CHECK(typed_chain[2]->id == "mid_b");
    CHECK(typed_chain[3]->id == "base");

    // Disable selected override: falls through in exact priority/registration order.
    override_low->is_available = false;
    const auto fallback_chain = reg.ResolveChainAs<FakeRules>(kSlot);
    REQUIRE(fallback_chain.size() == 3u);
    CHECK(fallback_chain[0]->id == "mid_a");
    CHECK(fallback_chain[1]->id == "mid_b");
    CHECK(fallback_chain[2]->id == "base");
}
