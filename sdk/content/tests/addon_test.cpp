#include <doctest/doctest.h>

#include "content/data/addon.hpp"

#include <stdexcept>
#include <string_view>

namespace {

void rejects(std::string_view json) {
    CHECK_THROWS_AS((void)content::data::parse_addon(json), std::runtime_error);
}

} // namespace

TEST_CASE("sdk_content_addon") {
    const auto forecast = content::data::parse_addon(
        " { \"feature\" : \"forecast\", \"id\" : \"second-sight\", \"version\" : 1 } ");
    REQUIRE_MESSAGE((forecast.id == "second-sight" && forecast.feature == content::data::Feature::Forecast),
                    "forecast addon was not parsed");

    const auto lighting = content::data::parse_addon(
        R"json({"version":1,"id":"alternate-addon-2","feature":"lighting"})json");
    REQUIRE_MESSAGE((lighting.id == "alternate-addon-2" && lighting.feature == content::data::Feature::Lighting), "lighting addon or custom id was not parsed");

    rejects(R"json({"version":1,"id":"prism","feature":"lighting","extra":0})json");
    rejects(R"json({"version":1,"id":"prism","feature":true})json");
    rejects(R"json({"version":1,"id":"Bad ID","feature":"forecast"})json");
    rejects(R"json({"version":1,"id":"prism","feature":"lighting","id":"other"})json");
    rejects(R"json({"version":1,"\u0069d":"prism","id":"other","feature":"lighting"})json");
    rejects(R"json({"version":1.0,"id":"prism","feature":"lighting"})json");
    return EXIT_SUCCESS;
}
