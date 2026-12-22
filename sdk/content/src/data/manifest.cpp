#include <engine/base/scalars.hpp>

#include "content/data/addon.hpp"
#include "content/data/campaign.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <simdjson.h>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace openbof::content {
namespace {
using simdjson::dom::array;
using simdjson::dom::element;
using simdjson::dom::object;

[[noreturn]] void invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid field '" + std::string(field) + "': " + std::string(reason));
}

// The DOM retains every decoded key. Validate the complete schema before looking
// up values so duplicate spellings cannot silently choose a different field.
object fields(element value, std::string_view context, std::initializer_list<std::string_view> expected) {
    object result;
    if (value.get_object().get(result)) invalid(context, "expected an object");
    for (const auto& member : result) {
        if (!std::ranges::contains(expected, member.key))
            invalid(context, "unknown field '" + std::string(member.key) + "'");
    }
    for (const auto key : expected) {
        if (result[key].error()) invalid(key, "required field is missing");
    }
    if (result.size() != expected.size()) invalid(context, "duplicate field");
    return result;
}

object manifest(simdjson::dom::parser& parser, std::string_view json, std::string_view name,
                std::initializer_list<std::string_view> expected) {
    element value;
    if (auto error = parser.parse(json.data(), json.size()).get(value)) {
        throw std::runtime_error("invalid " + std::string(name) + " JSON: " + simdjson::error_message(error));
    }
    const auto root = fields(value, name, expected);
    i64 version;
    if (root["version"].get_int64().get(version) || version != 1) invalid("version", "expected integer 1");
    return root;
}

std::string text(object record, std::string_view key, usize max_bytes) {
    std::string_view raw;
    if (record[key].get_string().get(raw)) invalid(key, "expected a string");
    if (raw.empty() || raw.size() > max_bytes)
        invalid(key, "string length must be 1.." + std::to_string(max_bytes) + " bytes");
    constexpr char kPrintableAsciiMin = 0x20;
    constexpr char kPrintableAsciiMax = 0x7E;
    for (const auto ch : raw) {
        if (ch < kPrintableAsciiMin || ch > kPrintableAsciiMax)
            invalid(key, "must contain printable ASCII only, without line breaks");
    }
    return std::string(raw);
}

std::string identifier(object root) {
    auto id = text(root, "id", 32);
    if (id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) {
        invalid("id", "must match [a-z0-9-]{1,32}");
    }
    return id;
}

i32 integer(object record, std::string_view key, i32 minimum, i32 maximum) {
    i64 n;
    if (record[key].get_int64().get(n)) invalid(key, "expected an integer");
    if (n < minimum || n > maximum)
        invalid(key, "must be between " + std::to_string(minimum) + " and " + std::to_string(maximum));
    return static_cast<i32>(n);
}

u32 color(element value, std::string_view field) {
    std::string_view raw;
    if (value.get_string().get(raw) || raw.size() != 6) invalid(field, "expected six hexadecimal digits");
    u32 result;
    const auto* const end = raw.begin() + raw.size();
    const auto parsed = std::from_chars(raw.begin(), end, result, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end) invalid(field, "expected six hexadecimal digits");
    return result;
}
} // namespace

Addon parse_addon(std::string_view json) {
    simdjson::dom::parser parser;
    const auto root = manifest(parser, json, "addon", {"version", "id", "feature"});
    const auto feature = text(root, "feature", 8);
    if (feature == "forecast") return {identifier(root), Feature::Forecast};
    if (feature == "lighting") return {identifier(root), Feature::Lighting};
    invalid("feature", "expected 'forecast' or 'lighting'");
}

Campaign parse_campaign(std::string_view json) {
    simdjson::dom::parser parser;
    const auto root = manifest(parser, json, "campaign",
                               {"version", "id", "title", "tagline", "hero", "ability", "item", "ending_a", "ending_b",
                                "palette", "max_hp", "attack", "heal", "chapters"});
    Campaign campaign;
    campaign.id = identifier(root);
    campaign.title = text(root, "title", 40);
    campaign.tagline = text(root, "tagline", 90);
    campaign.hero = text(root, "hero", 28);
    campaign.ability = text(root, "ability", 28);
    campaign.item = text(root, "item", 28);
    campaign.ending_a = text(root, "ending_a", 220);
    campaign.ending_b = text(root, "ending_b", 220);
    campaign.max_hp = integer(root, "max_hp", 10, 500);
    campaign.attack = integer(root, "attack", 1, 200);
    campaign.heal = integer(root, "heal", 1, 200);

    array palette;
    if (root["palette"].get_array().get(palette) || palette.size() != campaign.palette.size())
        invalid("palette", "expected four colors");
    constexpr std::string_view names[] = {"palette.sky_dark", "palette.midtone", "palette.highlight", "palette.accent"};
    usize i = 0;
    for (const auto entry : palette) {
        campaign.palette[i] = color(entry, names[i]);
        ++i;
    }

    array chapters;
    if (root["chapters"].get_array().get(chapters) || chapters.size() < 3 || chapters.size() > 12)
        invalid("chapters", "expected an array of 3 to 12 chapters");
    campaign.chapters.reserve(chapters.size());
    for (const auto chapter : chapters) {
        const auto row = fields(chapter, "chapters[" + std::to_string(campaign.chapters.size()) + "]",
                                {"place", "intro", "foe", "choice_a", "choice_b", "outro", "hp", "power", "price"});
        campaign.chapters.push_back(Chapter{.place = text(row, "place", 28),
                                            .intro = text(row, "intro", 220),
                                            .foe = text(row, "foe", 28),
                                            .choice_a = text(row, "choice_a", 52),
                                            .choice_b = text(row, "choice_b", 52),
                                            .outro = text(row, "outro", 220),
                                            .hp = integer(row, "hp", 1, 2000),
                                            .power = integer(row, "power", 1, 100),
                                            .price = integer(row, "price", 1, 100)});
    }
    return campaign;
}
} // namespace openbof::content
