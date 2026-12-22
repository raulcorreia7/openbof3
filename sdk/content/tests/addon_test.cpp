#include "content/data/addon.hpp"

#include <doctest/doctest.h>
#include <stdexcept>
#include <string_view>

namespace {

void Rejects(std::string_view json) {
    CHECK_THROWS_AS((void)openbof::content::ParseAddon(json), std::runtime_error);
}

} // namespace

TEST_CASE("sdk_content_addon") {
    const auto forecast =
        openbof::content::ParseAddon(R"json( { "feature" : "forecast", "id" : "second-sight", "version" : 1 } )json");
    REQUIRE_MESSAGE((forecast.id == "second-sight" && forecast.feature == openbof::content::Feature::Forecast),
                    "forecast addon was not parsed");

    const auto lighting =
        openbof::content::ParseAddon(R"json({"version":1,"id":"alternate-addon-2","feature":"lighting"})json");
    REQUIRE_MESSAGE((lighting.id == "alternate-addon-2" && lighting.feature == openbof::content::Feature::Lighting),
                    "lighting addon or custom id was not parsed");

    Rejects(R"json({"version":1,"id":"prism","feature":"lighting","extra":0})json");
    Rejects(R"json({"version":1,"id":"prism","feature":true})json");
    Rejects(R"json({"version":1,"id":"Bad ID","feature":"forecast"})json");
    Rejects(R"json({"version":1,"id":"prism","feature":"lighting","id":"other"})json");
    Rejects(R"json({"version":1,"\u0069d":"prism","id":"other","feature":"lighting"})json");
    Rejects(R"json({"version":1.0,"id":"prism","feature":"lighting"})json");
}
