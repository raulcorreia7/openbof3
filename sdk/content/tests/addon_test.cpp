#include "content/data/addon.hpp"

#include <doctest/doctest.h>
#include <stdexcept>
#include <string_view>

namespace {

void rejects(std::string_view json) {
    CHECK_THROWS_AS((void)openbof::content::parse_addon(json), std::runtime_error);
}

} // namespace

TEST_CASE("sdk_content_addon") {
    const auto forecast =
        openbof::content::parse_addon(R"json( { "feature" : "forecast", "id" : "second-sight", "version" : 1 } )json");
    REQUIRE_MESSAGE((forecast.id == "second-sight" && forecast.feature == openbof::content::Feature::Forecast),
                    "forecast addon was not parsed");

    const auto lighting =
        openbof::content::parse_addon(R"json({"version":1,"id":"alternate-addon-2","feature":"lighting"})json");
    REQUIRE_MESSAGE((lighting.id == "alternate-addon-2" && lighting.feature == openbof::content::Feature::Lighting),
                    "lighting addon or custom id was not parsed");

    rejects(R"json({"version":1,"id":"prism","feature":"lighting","extra":0})json");
    rejects(R"json({"version":1,"id":"prism","feature":true})json");
    rejects(R"json({"version":1,"id":"Bad ID","feature":"forecast"})json");
    rejects(R"json({"version":1,"id":"prism","feature":"lighting","id":"other"})json");
    rejects(R"json({"version":1,"\u0069d":"prism","id":"other","feature":"lighting"})json");
    rejects(R"json({"version":1.0,"id":"prism","feature":"lighting"})json");
}
