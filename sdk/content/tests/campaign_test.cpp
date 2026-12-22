#include "content/data/campaign.hpp"

#include <doctest/doctest.h>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view valid_campaign = R"json({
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

void rejects(std::string_view json, std::string_view expected) {
    try {
        (void)openbof::content::parse_campaign(json);
    } catch (const std::runtime_error& error) {
        CHECK_MESSAGE(std::string_view(error.what()).contains(expected), error.what());
        return;
    }
    FAIL("invalid campaign was accepted");
}

} // namespace

TEST_CASE("sdk_content_campaign") {
    const auto campaign = openbof::content::parse_campaign(valid_campaign);
    REQUIRE_MESSAGE((campaign.id == "test-campaign"), "campaign id was not parsed");
    REQUIRE_MESSAGE((campaign.palette[0] == 0x001122 && campaign.palette[3] == 0xddeeff),
                    "palette colors were not decoded");
    REQUIRE_MESSAGE((campaign.chapters.size() == 3 && campaign.chapters[2].hp == 60), "chapters were not parsed");

    auto invalid = std::string(valid_campaign);
    invalid.insert(invalid.find("\"max_hp\""), "\"surprise\": true,\n  ");
    rejects(invalid, "unknown field 'surprise'");

    invalid = std::string(valid_campaign);
    const auto id = invalid.find("test-campaign");
    invalid.replace(id, std::string("test-campaign").size(), "Test-Campaign");
    rejects(invalid, "id");

    invalid = std::string(valid_campaign);
    const auto hp = invalid.find("\"max_hp\": 100");
    invalid.replace(hp, std::string("\"max_hp\": 100").size(), "\"max_hp\": true");
    rejects(invalid, "max_hp");

    invalid = std::string(valid_campaign);
    const auto color = invalid.find("001122");
    invalid.replace(color, 6, "#01122");
    rejects(invalid, "palette.sky_dark");

    invalid = std::string(valid_campaign);
    invalid.insert(invalid.find("\"id\""), R"("\u0069d":"other",)");
    rejects(invalid, "duplicate field");

    invalid = std::string(valid_campaign);
    invalid.insert(invalid.find("\"hp\""), R"("hp":100,)");
    rejects(invalid, "duplicate field");

    rejects(std::string(valid_campaign) + " {}", "invalid campaign JSON");
}
