#include <content/localization/text.hpp>
#include <engine/core/scalars.hpp>

#include <array>
#include <doctest/doctest.h>
#include <stdexcept>
#include <vector>

#if defined(ENGINE_CONTENT_HAS_DATA)
  #include "content/data/addon.hpp"
  #include "content/data/campaign.hpp"

  #include <string>
  #include <string_view>
#endif

TEST_CASE("sdk_content_localization_text") {
    using namespace sdk::l10n;
    using enum TextEncoding;
    using std::byte;

    const std::vector<byte> bytes{byte{0x41}, byte{0xff}, byte{5},    byte{0}, byte{1},
                                  byte{0x8d}, byte{0x8f}, byte{0x91}, byte{0}, byte{0}};
    const auto text = DecodeText(Message, bytes);
    const auto& t = text.tokens;
    REQUIRE(t.size() == 9);
    CHECK(std::get<char32_t>(t[1]) == U' ');
    const auto color = std::get<TextControl>(t[2]);
    CHECK((color.code == TextCode::Color && color.operand == byte{0}));
    CHECK(std::get<TextControl>(t[3]).code == TextCode::Newline);
    CHECK((std::get<char32_t>(t[4]) == U'\uff0c' && std::get<char32_t>(t[5]) == U'\uff1a'));
    CHECK(std::get<byte>(t[6]) == byte{0x91});
    CHECK(EncodeText(text) == bytes);
    CHECK(std::get<byte>(DecodeText(Name, bytes).tokens[3]) == byte{1});

    for (core::i32 i = 0; i < 256; ++i) {
        const std::vector<byte> pair{static_cast<byte>(i), byte{0}};
        for (auto mode : {Message, Name}) CHECK(EncodeText(DecodeText(mode, pair)) == pair);
    }
    for (core::i32 op : {4, 5, 7, 8, 10, 12, 18, 19, 20, 21, 22}) {
        std::array tail{static_cast<byte>(op)};
        CHECK_THROWS_AS((void)DecodeText(Message, tail), std::runtime_error);
    }
    CHECK_THROWS_AS((void)EncodeText({Message, {U':'}}), std::runtime_error);
    CHECK_THROWS_AS((void)EncodeText({Message, {byte{5}}}), std::runtime_error);
    CHECK_THROWS_AS((void)EncodeText({Message, {TextControl{TextCode::Insert, {}}}}), std::runtime_error);
    CHECK_THROWS_AS((void)EncodeText({Message, {TextControl{TextCode::End, byte{0}}}}), std::runtime_error);
    CHECK_THROWS_AS((void)EncodeText({Name, {TextControl{TextCode::Page, {}}}}), std::runtime_error);
}

#if defined(ENGINE_CONTENT_HAS_DATA)
TEST_CASE("sdk_content_addon") {
    const auto forecast =
        sdk::content::ParseAddon(R"json( { "feature" : "forecast", "id" : "second-sight", "version" : 1 } )json");
    REQUIRE((forecast.id == "second-sight" && forecast.feature == sdk::content::Feature::Forecast));
    const auto lighting =
        sdk::content::ParseAddon(R"json({"version":1,"id":"alternate-addon-2","feature":"lighting"})json");
    REQUIRE((lighting.id == "alternate-addon-2" && lighting.feature == sdk::content::Feature::Lighting));

    for (std::string_view bad : {
             R"json({"version":1,"id":"prism","feature":"lighting","extra":0})json",
             R"json({"version":1,"id":"prism","feature":true})json",
             R"json({"version":1,"id":"Bad ID","feature":"forecast"})json",
             R"json({"version":1,"id":"prism","feature":"lighting","id":"other"})json",
             R"json({"version":1,"\u0069d":"prism","id":"other","feature":"lighting"})json",
             R"json({"version":1.0,"id":"prism","feature":"lighting"})json",
         }) {
        CHECK_THROWS_AS((void)sdk::content::ParseAddon(bad), std::runtime_error);
    }
}

TEST_CASE("sdk_content_campaign") {
    constexpr std::string_view kValid = R"json({
  "version": 1, "id": "test-campaign", "title": "Synthetic Test", "tagline": "A small test world",
  "hero": "Test Hero", "ability": "Bright Spark", "item": "Test Tonic",
  "ending_a": "The first synthetic ending.", "ending_b": "The second synthetic ending.",
  "palette": ["001122", "334455", "AABBCC", "DDEEFF"], "max_hp": 100, "attack": 12, "heal": 25,
  "chapters": [
    {"place":"Test Field","intro":"A synthetic opening.","foe":"Paper Beast","choice_a":"Follow the light","choice_b":"Stay on the path","outro":"The field is quiet.","hp":30,"power":4,"price":2},
    {"place":"Test Bridge","intro":"A synthetic crossing.","foe":"Paper Wisp","choice_a":"Cross carefully","choice_b":"Call for help","outro":"The bridge holds.","hp":45,"power":7,"price":3},
    {"place":"Test Gate","intro":"A synthetic finale.","foe":"Paper Keeper","choice_a":"Open the gate","choice_b":"Turn away","outro":"The test is complete.","hp":60,"power":10,"price":4}
  ]
})json";

    const auto c = sdk::content::ParseCampaign(kValid);
    REQUIRE(c.id == "test-campaign");
    REQUIRE((c.palette[0] == 0x001122 && c.palette[3] == 0xddeeff));
    REQUIRE((c.chapters.size() == 3 && c.chapters[2].hp == 60));

    auto rejects = [](std::string_view json, std::string_view expected) {
        try {
            (void)sdk::content::ParseCampaign(json);
            FAIL("invalid campaign was accepted");
        } catch (const std::runtime_error& e) {
            CHECK_MESSAGE(std::string_view(e.what()).contains(expected), e.what());
        }
    };
    struct Case {
        std::string_view find, rep, expected;
        bool insert;
    };
    for (const auto& tc : std::array<Case, 6>{{
             {"\"max_hp\"", "\"surprise\": true,\n  ", "unknown field 'surprise'", true},
             {"test-campaign", "Test-Campaign", "id", false},
             {"\"max_hp\": 100", "\"max_hp\": true", "max_hp", false},
             {"001122", "#01122", "palette.sky_dark", false},
             {"\"id\"", R"("\u0069d":"other",)", "duplicate field", true},
             {"\"hp\"", R"("hp":100,)", "duplicate field", true},
         }}) {
        std::string s(kValid);
        const auto pos = s.find(tc.find);
        if (tc.insert)
            s.insert(pos, tc.rep);
        else
            s.replace(pos, tc.find.size(), tc.rep);
        rejects(s, tc.expected);
    }
    rejects(std::string(kValid) + " {}", "invalid campaign JSON");
}
#endif
