#include <engine/core/json/json.hpp>
#include <engine/core/scalars.hpp>

#include "content/data/addon.hpp"
#include "content/data/campaign.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

namespace sdk::content {
namespace {

[[noreturn]] void Invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid field '" + std::string(field) + "': " + std::string(reason));
}

[[nodiscard]] bool ReadInt64(const core::json::Value* val, i64& out) noexcept {
    if (val == nullptr || (!val->IsInt() && !val->IsUint())) return false;
    const auto parsed = val->AsI64();
    if (!parsed) return false;
    out = *parsed;
    return true;
}

// The DOM retains every decoded key. Validate the complete schema before looking
// up values so duplicate spellings cannot silently choose a different field.
void ValidateFields(const core::json::Value& value, std::string_view context,
                    std::initializer_list<std::string_view> expected) {
    const auto* obj = value.AsObject();
    if (obj == nullptr) Invalid(context, "expected an object");
    for (const auto& [k, _] : *obj) {
        if (!std::ranges::contains(expected, std::string_view{k})) {
            Invalid(context, "unknown field '" + k + "'");
        }
    }
    for (const auto req : expected) {
        if (value.find(req) == nullptr) Invalid(req, "required field is missing");
    }
    if (obj->size() != expected.size()) Invalid(context, "duplicate field");
}

core::json::Value ParseDoc(std::string_view json, std::string_view name) {
    auto parsed = core::json::ParseText(json);
    if (!parsed) {
        throw std::runtime_error("invalid " + std::string(name) + " JSON: " + parsed.error());
    }
    return std::move(*parsed);
}

void ValidateManifest(const core::json::Value& doc, std::string_view name,
                      std::initializer_list<std::string_view> expected) {
    ValidateFields(doc, name, expected);
    i64 version = 0;
    if (!ReadInt64(doc.find("version"), version) || version != 1) Invalid("version", "expected integer 1");
}

std::string Text(const core::json::Value& record, std::string_view key, usize max_bytes) {
    const core::json::Value* v = record.find(key);
    const auto raw = v != nullptr ? v->AsString() : std::nullopt;
    if (!raw) Invalid(key, "expected a string");
    if (raw->empty() || raw->size() > max_bytes)
        Invalid(key, "string length must be 1.." + std::to_string(max_bytes) + " bytes");
    constexpr char kPrintableAsciiMin = 0x20;
    constexpr char kPrintableAsciiMax = 0x7E;
    for (const auto ch : *raw) {
        if (ch < kPrintableAsciiMin || ch > kPrintableAsciiMax)
            Invalid(key, "must contain printable ASCII only, without line breaks");
    }
    return std::string(*raw);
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

std::string Identifier(const core::json::Value& root) {
    auto id = Text(root, "id", kMaxIdBytes);
    if (id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) {
        Invalid("id", "must match [a-z0-9-]{1,32}");
    }
    return id;
}

i32 Integer(const core::json::Value& record, std::string_view key, i32 minimum, i32 maximum) {
    i64 n = 0;
    if (!ReadInt64(record.find(key), n)) Invalid(key, "expected an integer");
    if (n < minimum || n > maximum)
        Invalid(key, "must be between " + std::to_string(minimum) + " and " + std::to_string(maximum));
    return static_cast<i32>(n);
}

u32 Color(const core::json::Value& value, std::string_view field) {
    const auto raw = value.AsString();
    if (!raw || raw->size() != kHexColorDigits) Invalid(field, "expected six hexadecimal digits");
    u32 result = 0;
    const auto* const begin = raw->data();
    const auto* const end = begin + raw->size();
    const auto parsed = std::from_chars(begin, end, result, kHexBase);
    if (parsed.ec != std::errc{} || parsed.ptr != end) Invalid(field, "expected six hexadecimal digits");
    return result;
}
} // namespace

Addon ParseAddon(std::string_view json) {
    const auto root = ParseDoc(json, "addon");
    ValidateManifest(root, "addon", {"version", "id", "feature"});
    const auto feature = Text(root, "feature", 8);
    if (feature == "forecast") return {Identifier(root), Feature::Forecast};
    if (feature == "lighting") return {Identifier(root), Feature::Lighting};
    Invalid("feature", "expected 'forecast' or 'lighting'");
}

Campaign ParseCampaign(std::string_view json) {
    const auto root = ParseDoc(json, "campaign");
    ValidateManifest(root, "campaign",
                     {"version", "id", "title", "tagline", "hero", "ability", "item", "ending_a", "ending_b", "palette",
                      "max_hp", "attack", "heal", "chapters"});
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

    const core::json::Value* palette_val = root.find("palette");
    const auto* palette = palette_val != nullptr ? palette_val->AsArray() : nullptr;
    if (palette == nullptr || palette->size() != campaign.palette.size()) Invalid("palette", "expected four colors");
    constexpr std::string_view kNames[] = {"palette.sky_dark", "palette.midtone", "palette.highlight",
                                           "palette.accent"};
    for (usize i = 0; i < palette->size(); ++i) {
        campaign.palette[i] = Color((*palette)[i], kNames[i]);
    }

    const core::json::Value* chapters_val = root.find("chapters");
    const auto* chapters = chapters_val != nullptr ? chapters_val->AsArray() : nullptr;
    if (chapters == nullptr || chapters->size() < kMinChapters || chapters->size() > kMaxChapters)
        Invalid("chapters", "expected an array of 3 to 12 chapters");
    campaign.chapters.reserve(chapters->size());
    for (const core::json::Value& chapter : *chapters) {
        ValidateFields(chapter, "chapters[" + std::to_string(campaign.chapters.size()) + "]",
                       {"place", "intro", "foe", "choice_a", "choice_b", "outro", "hp", "power", "price"});
        campaign.chapters.push_back(Chapter{.place = Text(chapter, "place", kMaxShortNameBytes),
                                            .intro = Text(chapter, "intro", kMaxParagraphBytes),
                                            .foe = Text(chapter, "foe", kMaxShortNameBytes),
                                            .choice_a = Text(chapter, "choice_a", kMaxChoiceBytes),
                                            .choice_b = Text(chapter, "choice_b", kMaxChoiceBytes),
                                            .outro = Text(chapter, "outro", kMaxParagraphBytes),
                                            .hp = Integer(chapter, "hp", 1, kMaxChapterHp),
                                            .power = Integer(chapter, "power", 1, kMaxChapterPower),
                                            .price = Integer(chapter, "price", 1, kMaxChapterPrice)});
    }
    return campaign;
}
} // namespace sdk::content
