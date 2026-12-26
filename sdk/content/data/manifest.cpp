#include <engine/core/scalars.hpp>

#include "content/data/addon.hpp"
#include "content/data/campaign.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <yyjson.h>

namespace openbof::content {
namespace {

using DocPtr = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

[[noreturn]] void Invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid field '" + std::string(field) + "': " + std::string(reason));
}

[[nodiscard]] bool ReadInt64(yyjson_val* val, i64& out) noexcept {
    if (val == nullptr) return false;
    if (yyjson_is_sint(val)) {
        out = static_cast<i64>(yyjson_get_sint(val));
        return true;
    }
    if (yyjson_is_uint(val)) {
        const u64 u = static_cast<u64>(yyjson_get_uint(val));
        if (u <= static_cast<u64>(std::numeric_limits<i64>::max())) {
            out = static_cast<i64>(u);
            return true;
        }
    }
    return false;
}

[[nodiscard]] yyjson_val* ObjField(yyjson_val* obj, std::string_view key) noexcept {
    return yyjson_obj_getn(obj, key.data(), key.size());
}

// The DOM retains every decoded key. Validate the complete schema before looking
// up values so duplicate spellings cannot silently choose a different field.
yyjson_val* Fields(yyjson_val* value, std::string_view context, std::initializer_list<std::string_view> expected) {
    if (value == nullptr || !yyjson_is_obj(value)) Invalid(context, "expected an object");
    usize idx = 0;
    usize max = 0;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(value, idx, max, key, val) {
        const std::string_view k{yyjson_get_str(key), yyjson_get_len(key)};
        if (!std::ranges::contains(expected, k)) Invalid(context, "unknown field '" + std::string(k) + "'");
    }
    for (const auto req : expected) {
        if (ObjField(value, req) == nullptr) Invalid(req, "required field is missing");
    }
    if (yyjson_obj_size(value) != expected.size()) Invalid(context, "duplicate field");
    return value;
}

DocPtr ParseDoc(std::string_view json, std::string_view name) {
    yyjson_read_err err{};
    DocPtr doc(yyjson_read_opts(const_cast<char*>(json.data()), json.size(), YYJSON_READ_NOFLAG, nullptr, &err),
               &yyjson_doc_free);
    if (!doc) {
        throw std::runtime_error("invalid " + std::string(name) + " JSON: " + (err.msg ? err.msg : "parse error"));
    }
    return doc;
}

yyjson_val* ValidateManifest(yyjson_doc* doc, std::string_view name, std::initializer_list<std::string_view> expected) {
    yyjson_val* root = Fields(yyjson_doc_get_root(doc), name, expected);
    i64 version = 0;
    if (!ReadInt64(ObjField(root, "version"), version) || version != 1) Invalid("version", "expected integer 1");
    return root;
}

std::string Text(yyjson_val* record, std::string_view key, usize max_bytes) {
    yyjson_val* v = ObjField(record, key);
    if (v == nullptr || !yyjson_is_str(v)) Invalid(key, "expected a string");
    const std::string_view raw{yyjson_get_str(v), yyjson_get_len(v)};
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

std::string Identifier(yyjson_val* root) {
    auto id = Text(root, "id", kMaxIdBytes);
    if (id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) {
        Invalid("id", "must match [a-z0-9-]{1,32}");
    }
    return id;
}

i32 Integer(yyjson_val* record, std::string_view key, i32 minimum, i32 maximum) {
    i64 n = 0;
    if (!ReadInt64(ObjField(record, key), n)) Invalid(key, "expected an integer");
    if (n < minimum || n > maximum)
        Invalid(key, "must be between " + std::to_string(minimum) + " and " + std::to_string(maximum));
    return static_cast<i32>(n);
}

u32 Color(yyjson_val* value, std::string_view field) {
    if (value == nullptr || !yyjson_is_str(value)) Invalid(field, "expected six hexadecimal digits");
    const std::string_view raw{yyjson_get_str(value), yyjson_get_len(value)};
    if (raw.size() != kHexColorDigits) Invalid(field, "expected six hexadecimal digits");
    u32 result = 0;
    const auto* const end = raw.begin() + raw.size();
    const auto parsed = std::from_chars(raw.begin(), end, result, kHexBase);
    if (parsed.ec != std::errc{} || parsed.ptr != end) Invalid(field, "expected six hexadecimal digits");
    return result;
}
} // namespace

Addon ParseAddon(std::string_view json) {
    auto doc = ParseDoc(json, "addon");
    yyjson_val* root = ValidateManifest(doc.get(), "addon", {"version", "id", "feature"});
    const auto feature = Text(root, "feature", 8);
    if (feature == "forecast") return {Identifier(root), Feature::Forecast};
    if (feature == "lighting") return {Identifier(root), Feature::Lighting};
    Invalid("feature", "expected 'forecast' or 'lighting'");
}

Campaign ParseCampaign(std::string_view json) {
    auto doc = ParseDoc(json, "campaign");
    yyjson_val* root = ValidateManifest(doc.get(), "campaign",
                                        {"version", "id", "title", "tagline", "hero", "ability", "item", "ending_a",
                                         "ending_b", "palette", "max_hp", "attack", "heal", "chapters"});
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

    yyjson_val* palette = ObjField(root, "palette");
    if (palette == nullptr || !yyjson_is_arr(palette) || yyjson_arr_size(palette) != campaign.palette.size())
        Invalid("palette", "expected four colors");
    constexpr std::string_view kNames[] = {"palette.sky_dark", "palette.midtone", "palette.highlight",
                                           "palette.accent"};
    usize i = 0;
    usize p_idx = 0;
    usize p_max = 0;
    yyjson_val* entry = nullptr;
    yyjson_arr_foreach(palette, p_idx, p_max, entry) {
        campaign.palette[i] = Color(entry, kNames[i]);
        ++i;
    }

    yyjson_val* chapters = ObjField(root, "chapters");
    if (chapters == nullptr || !yyjson_is_arr(chapters) || yyjson_arr_size(chapters) < kMinChapters ||
        yyjson_arr_size(chapters) > kMaxChapters)
        Invalid("chapters", "expected an array of 3 to 12 chapters");
    campaign.chapters.reserve(yyjson_arr_size(chapters));
    usize c_idx = 0;
    usize c_max = 0;
    yyjson_val* chapter = nullptr;
    yyjson_arr_foreach(chapters, c_idx, c_max, chapter) {
        yyjson_val* row = Fields(chapter, "chapters[" + std::to_string(campaign.chapters.size()) + "]",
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
