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

namespace text_section {

using namespace sdk::l10n;
using enum TextEncoding;
using std::byte;

namespace {

void CheckRoundTrip(const std::vector<byte>& bytes) {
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
}

} // namespace

TEST_CASE("sdk_content_localization_text") {
    const std::vector<byte> bytes{byte{0x41}, byte{0xff}, byte{5},    byte{0}, byte{1},
                                  byte{0x8d}, byte{0x8f}, byte{0x91}, byte{0}, byte{0}};
    CheckRoundTrip(bytes);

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

} // namespace text_section

#if defined(ENGINE_CONTENT_HAS_DATA)
namespace addon_section {

namespace {

void Rejects(std::string_view json) {
    CHECK_THROWS_AS((void)sdk::content::ParseAddon(json), std::runtime_error);
}

} // namespace

TEST_CASE("sdk_content_addon") {
    const auto forecast =
        sdk::content::ParseAddon(R"json( { "feature" : "forecast", "id" : "second-sight", "version" : 1 } )json");
    REQUIRE_MESSAGE((forecast.id == "second-sight" && forecast.feature == sdk::content::Feature::Forecast),
                    "forecast addon was not parsed");

    const auto lighting =
        sdk::content::ParseAddon(R"json({"version":1,"id":"alternate-addon-2","feature":"lighting"})json");
    REQUIRE_MESSAGE((lighting.id == "alternate-addon-2" && lighting.feature == sdk::content::Feature::Lighting),
                    "lighting addon or custom id was not parsed");

    Rejects(R"json({"version":1,"id":"prism","feature":"lighting","extra":0})json");
    Rejects(R"json({"version":1,"id":"prism","feature":true})json");
    Rejects(R"json({"version":1,"id":"Bad ID","feature":"forecast"})json");
    Rejects(R"json({"version":1,"id":"prism","feature":"lighting","id":"other"})json");
    Rejects(R"json({"version":1,"\u0069d":"prism","id":"other","feature":"lighting"})json");
    Rejects(R"json({"version":1.0,"id":"prism","feature":"lighting"})json");
}

} // namespace addon_section

namespace campaign_section {

namespace {

constexpr std::string_view kValidCampaign = R"json({
  "version": 1,
  "id": "test-campaign",
  "title": "Synthetic Test",
  "tagline": "A small test world",
  "hero": "Test Hero",
  "ability": "Bright Spark",
  "item": "Test Tonic",
  "ending_a": "The first synthetic ending.",
  "ending_b": "The second synthetic ending.",
  "palette": ["001122", "334455", "AABBCC", "DDEEFF"],
  "max_hp": 100,
  "attack": 12,
  "heal": 25,
  "chapters": [
    {"place":"Test Field","intro":"A synthetic opening.","foe":"Paper Beast","choice_a":"Follow the light","choice_b":"Stay on the path","outro":"The field is quiet.","hp":30,"power":4,"price":2},
    {"place":"Test Bridge","intro":"A synthetic crossing.","foe":"Paper Wisp","choice_a":"Cross carefully","choice_b":"Call for help","outro":"The bridge holds.","hp":45,"power":7,"price":3},
    {"place":"Test Gate","intro":"A synthetic finale.","foe":"Paper Keeper","choice_a":"Open the gate","choice_b":"Turn away","outro":"The test is complete.","hp":60,"power":10,"price":4}
  ]
})json";

void Rejects(std::string_view json, std::string_view expected) {
    try {
        (void)sdk::content::ParseCampaign(json);
    } catch (const std::runtime_error& error) {
        CHECK_MESSAGE(std::string_view(error.what()).contains(expected), error.what());
        return;
    }
    FAIL("invalid campaign was accepted");
}

} // namespace

TEST_CASE("sdk_content_campaign") {
    const auto campaign = sdk::content::ParseCampaign(kValidCampaign);
    REQUIRE_MESSAGE((campaign.id == "test-campaign"), "campaign id was not parsed");
    REQUIRE_MESSAGE((campaign.palette[0] == 0x001122 && campaign.palette[3] == 0xddeeff),
                    "palette colors were not decoded");
    REQUIRE_MESSAGE((campaign.chapters.size() == 3 && campaign.chapters[2].hp == 60), "chapters were not parsed");

    auto invalid = std::string(kValidCampaign);
    invalid.insert(invalid.find("\"max_hp\""), "\"surprise\": true,\n  ");
    Rejects(invalid, "unknown field 'surprise'");

    invalid = std::string(kValidCampaign);
    const auto id = invalid.find("test-campaign");
    invalid.replace(id, std::string("test-campaign").size(), "Test-Campaign");
    Rejects(invalid, "id");

    invalid = std::string(kValidCampaign);
    const auto hp = invalid.find("\"max_hp\": 100");
    invalid.replace(hp, std::string("\"max_hp\": 100").size(), "\"max_hp\": true");
    Rejects(invalid, "max_hp");

    invalid = std::string(kValidCampaign);
    const auto color = invalid.find("001122");
    invalid.replace(color, 6, "#01122");
    Rejects(invalid, "palette.sky_dark");

    invalid = std::string(kValidCampaign);
    invalid.insert(invalid.find("\"id\""), R"("\u0069d":"other",)");
    Rejects(invalid, "duplicate field");

    invalid = std::string(kValidCampaign);
    invalid.insert(invalid.find("\"hp\""), R"("hp":100,)");
    Rejects(invalid, "duplicate field");

    Rejects(std::string(kValidCampaign) + " {}", "invalid campaign JSON");
}

} // namespace campaign_section
#endif
