#include <engine/core/scalars.hpp>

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

[[noreturn]] void Invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid field '" + std::string(field) + "': " + std::string(reason));
}

// The DOM retains every decoded key. Validate the complete schema before looking
// up values so duplicate spellings cannot silently choose a different field.
object Fields(element value, std::string_view context, std::initializer_list<std::string_view> expected) {
    object result;
    if (value.get_object().get(result)) Invalid(context, "expected an object");
    for (const auto& member : result) {
        if (!std::ranges::contains(expected, member.key))
            Invalid(context, "unknown field '" + std::string(member.key) + "'");
    }
    for (const auto key : expected) {
        if (result[key].error()) Invalid(key, "required field is missing");
    }
    if (result.size() != expected.size()) Invalid(context, "duplicate field");
    return result;
}

object Manifest(simdjson::dom::parser& parser, std::string_view json, std::string_view name,
                std::initializer_list<std::string_view> expected) {
    element value;
    if (auto error = parser.parse(json.data(), json.size()).get(value)) {
        throw std::runtime_error("invalid " + std::string(name) + " JSON: " + simdjson::error_message(error));
    }
    const auto root = Fields(value, name, expected);
    i64 version;
    if (root["version"].get_int64().get(version) || version != 1) Invalid("version", "expected integer 1");
    return root;
}

std::string Text(object record, std::string_view key, usize max_bytes) {
    std::string_view raw;
    if (record[key].get_string().get(raw)) Invalid(key, "expected a string");
    if (raw.empty() || raw.size() > max_bytes)
        Invalid(key, "string length must be 1.." + std::to_string(max_bytes) + " bytes");
    constexpr char kPrintableAsciiMin = 0x20;
    constexpr char kPrintableAsciiMax = 0x7E;
    for (const auto ch : raw) {
        if (ch < kPrintableAsciiMin || ch > kPrintableAsciiMax)
            Invalid(key, "must contain printable ASCII only, without line breaks");
    }
    return std::string(raw);
}

constexpr usize kMaxIdBytes = 32;
constexpr usize kHexColorDigits = 6;
constexpr int kHexBase = 16;
constexpr usize kMaxTitleBytes = 40;
constexpr usize kMaxTaglineBytes = 90;
constexpr usize kMaxShortNameBytes = 28;
constexpr usize kMaxChoiceBytes = 52;
constexpr usize kMaxParagraphBytes = 220;
constexpr i32 kMinCampaignMaxHp = 10;
constexpr i32 kMaxCampaignMaxHp = 500;
constexpr i32 kMaxCampaignStat = 200;
constexpr usize kMinChapters = 3;
constexpr usize kMaxChapters = 12;
constexpr i32 kMaxChapterHp = 2000;
constexpr i32 kMaxChapterPower = 100;
constexpr i32 kMaxChapterPrice = 100;

std::string Identifier(object root) {
    auto id = Text(root, "id", kMaxIdBytes);
    if (id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) {
        Invalid("id", "must match [a-z0-9-]{1,32}");
    }
    return id;
}

i32 Integer(object record, std::string_view key, i32 minimum, i32 maximum) {
    i64 n;
    if (record[key].get_int64().get(n)) Invalid(key, "expected an integer");
    if (n < minimum || n > maximum)
        Invalid(key, "must be between " + std::to_string(minimum) + " and " + std::to_string(maximum));
    return static_cast<i32>(n);
}

u32 Color(element value, std::string_view field) {
    std::string_view raw;
    if (value.get_string().get(raw) || raw.size() != kHexColorDigits) Invalid(field, "expected six hexadecimal digits");
    u32 result;
    const auto* const end = raw.begin() + raw.size();
    const auto parsed = std::from_chars(raw.begin(), end, result, kHexBase);
    if (parsed.ec != std::errc{} || parsed.ptr != end) Invalid(field, "expected six hexadecimal digits");
    return result;
}
} // namespace

Addon ParseAddon(std::string_view json) {
    simdjson::dom::parser parser;
    const auto root = Manifest(parser, json, "addon", {"version", "id", "feature"});
    const auto feature = Text(root, "feature", 8);
    if (feature == "forecast") return {Identifier(root), Feature::Forecast};
    if (feature == "lighting") return {Identifier(root), Feature::Lighting};
    Invalid("feature", "expected 'forecast' or 'lighting'");
}

Campaign ParseCampaign(std::string_view json) {
    simdjson::dom::parser parser;
    const auto root = Manifest(parser, json, "campaign",
                               {"version", "id", "title", "tagline", "hero", "ability", "item", "ending_a", "ending_b",
                                "palette", "max_hp", "attack", "heal", "chapters"});
    Campaign campaign;
    campaign.id = Identifier(root);
    campaign.title = Text(root, "title", kMaxTitleBytes);
    campaign.tagline = Text(root, "tagline", kMaxTaglineBytes);
    campaign.hero = Text(root, "hero", kMaxShortNameBytes);
    campaign.ability = Text(root, "ability", kMaxShortNameBytes);
    campaign.item = Text(root, "item", kMaxShortNameBytes);
    campaign.ending_a = Text(root, "ending_a", kMaxParagraphBytes);
    campaign.ending_b = Text(root, "ending_b", kMaxParagraphBytes);
    campaign.max_hp = Integer(root, "max_hp", kMinCampaignMaxHp, kMaxCampaignMaxHp);
    campaign.attack = Integer(root, "attack", 1, kMaxCampaignStat);
    campaign.heal = Integer(root, "heal", 1, kMaxCampaignStat);

    array palette;
    if (root["palette"].get_array().get(palette) || palette.size() != campaign.palette.size())
        Invalid("palette", "expected four colors");
    constexpr std::string_view kNames[] = {"palette.sky_dark", "palette.midtone", "palette.highlight",
                                           "palette.accent"};
    usize i = 0;
    for (const auto entry : palette) {
        campaign.palette[i] = Color(entry, kNames[i]);
        ++i;
    }

    array chapters;
    if (root["chapters"].get_array().get(chapters) || chapters.size() < kMinChapters || chapters.size() > kMaxChapters)
        Invalid("chapters", "expected an array of 3 to 12 chapters");
    campaign.chapters.reserve(chapters.size());
    for (const auto chapter : chapters) {
        const auto row = Fields(chapter, "chapters[" + std::to_string(campaign.chapters.size()) + "]",
                                {"place", "intro", "foe", "choice_a", "choice_b", "outro", "hp", "power", "price"});
        campaign.chapters.push_back(Chapter{.place = Text(row, "place", kMaxShortNameBytes),
                                            .intro = Text(row, "intro", kMaxParagraphBytes),
                                            .foe = Text(row, "foe", kMaxShortNameBytes),
                                            .choice_a = Text(row, "choice_a", kMaxChoiceBytes),
                                            .choice_b = Text(row, "choice_b", kMaxChoiceBytes),
                                            .outro = Text(row, "outro", kMaxParagraphBytes),
                                            .hp = Integer(row, "hp", 1, kMaxChapterHp),
                                            .power = Integer(row, "power", 1, kMaxChapterPower),
                                            .price = Integer(row, "price", 1, kMaxChapterPrice)});
    }
    return campaign;
}
} // namespace openbof::content
