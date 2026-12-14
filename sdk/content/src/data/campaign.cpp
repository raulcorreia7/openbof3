#include "content/data/campaign.hpp"

#include <json-c/json.h>

#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace content::data {
namespace {

using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

[[noreturn]] void invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid campaign field '" + std::string(field) + "': " +
                             std::string(reason));
}

void check_fields(json_object* object, std::string_view context,
                  std::initializer_list<std::string_view> expected) {
    if (json_object_get_type(object) != json_type_object) {
        invalid(context, "expected an object");
    }

    json_object_object_foreach(object, key, value) {
        (void)value;
        bool known = false;
        for (const auto field : expected) {
            if (field == key) {
                known = true;
                break;
            }
        }
        if (!known) {
            invalid(context, "unknown field '" + std::string(key) + "'");
        }
    }

    for (const auto field : expected) {
        json_object* value = nullptr;
        if (!json_object_object_get_ex(object, std::string(field).c_str(), &value)) {
            invalid(field, "required field is missing");
        }
    }
}

json_object* member(json_object* object, std::string_view key) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(object, std::string(key).c_str(), &value)) {
        invalid(key, "required field is missing");
    }
    return value;
}

std::string string_value(json_object* value, std::string_view field,
                         std::size_t max_bytes) {
    if (json_object_get_type(value) != json_type_string) {
        invalid(field, "expected a string");
    }

    const auto* raw = json_object_get_string(value);
    const auto length = static_cast<std::size_t>(json_object_get_string_len(value));
    if (length == 0 || length > max_bytes) {
        invalid(field, "string length must be 1.." + std::to_string(max_bytes) + " bytes");
    }
    for (std::size_t i = 0; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(raw[i]);
        if (byte < 0x20 || byte > 0x7e) {
            invalid(field, "must contain printable ASCII only, without line breaks");
        }
    }
    return std::string(raw, length);
}

int integer_value(json_object* value, std::string_view field, int minimum, int maximum) {
    if (json_object_get_type(value) != json_type_int) {
        invalid(field, "expected an integer");
    }
    const auto number = json_object_get_int64(value);
    if (number < minimum || number > maximum) {
        invalid(field, "must be between " + std::to_string(minimum) + " and " +
                           std::to_string(maximum));
    }
    return static_cast<int>(number);
}

bool valid_id(std::string_view id) {
    if (id.empty() || id.size() > 32) {
        return false;
    }
    for (const char ch : id) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) {
            return false;
        }
    }
    return true;
}

unsigned palette_value(json_object* value, std::string_view field) {
    if (json_object_get_type(value) != json_type_string) {
        invalid(field, "expected a six-digit hexadecimal string without '#'");
    }
    const auto* raw = json_object_get_string(value);
    if (json_object_get_string_len(value) != 6) {
        invalid(field, "expected exactly six hexadecimal digits without '#'");
    }
    unsigned result = 0;
    for (int i = 0; i < 6; ++i) {
        const unsigned char ch = static_cast<unsigned char>(raw[i]);
        unsigned digit = 0;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') digit = ch - 'A' + 10;
        else invalid(field, "expected exactly six hexadecimal digits without '#'");
        result = (result << 4) | digit;
    }
    return result;
}

} // namespace

Campaign parse_campaign(std::string_view json) {
    if (json.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("campaign JSON is too large");
    }

    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> tokener(
        json_tokener_new(), &json_tokener_free);
    if (!tokener) {
        throw std::runtime_error("could not allocate JSON parser");
    }
    json_tokener_set_flags(tokener.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json root(json_tokener_parse_ex(tokener.get(), json.data(), static_cast<int>(json.size())),
              &json_object_put);
    if (json_tokener_get_error(tokener.get()) != json_tokener_success || !root) {
        const auto* description = json_tokener_error_desc(json_tokener_get_error(tokener.get()));
        throw std::runtime_error(std::string("invalid campaign JSON: ") + description);
    }
    auto consumed = json_tokener_get_parse_end(tokener.get());
    while (consumed < json.size() &&
           (json[consumed] == ' ' || json[consumed] == '\t' || json[consumed] == '\n' ||
            json[consumed] == '\r')) {
        ++consumed;
    }
    if (consumed != json.size()) {
        throw std::runtime_error("invalid campaign JSON: trailing data");
    }

    check_fields(root.get(), "campaign", {"version", "id", "title", "tagline", "hero",
                                           "ability", "item", "ending_a", "ending_b", "palette",
                                           "max_hp", "attack", "heal", "chapters"});
    if (integer_value(member(root.get(), "version"), "version", 1, 1) != 1) {
        invalid("version", "unsupported version");
    }

    Campaign campaign;
    campaign.id = string_value(member(root.get(), "id"), "id", 32);
    if (!valid_id(campaign.id)) {
        invalid("id", "must match [a-z0-9-]{1,32}");
    }
    campaign.title = string_value(member(root.get(), "title"), "title", 40);
    campaign.tagline = string_value(member(root.get(), "tagline"), "tagline", 90);
    campaign.hero = string_value(member(root.get(), "hero"), "hero", 28);
    campaign.ability = string_value(member(root.get(), "ability"), "ability", 28);
    campaign.item = string_value(member(root.get(), "item"), "item", 28);
    campaign.ending_a = string_value(member(root.get(), "ending_a"), "ending_a", 220);
    campaign.ending_b = string_value(member(root.get(), "ending_b"), "ending_b", 220);
    campaign.max_hp = integer_value(member(root.get(), "max_hp"), "max_hp", 10, 500);
    campaign.attack = integer_value(member(root.get(), "attack"), "attack", 1, 200);
    campaign.heal = integer_value(member(root.get(), "heal"), "heal", 1, 200);

    auto* palette = member(root.get(), "palette");
    if (json_object_get_type(palette) != json_type_array || json_object_array_length(palette) != 4) {
        invalid("palette", "expected four colors: sky dark, midtone, highlight, accent");
    }
    constexpr std::string_view palette_names[] = {"palette.sky_dark", "palette.midtone",
                                                  "palette.highlight", "palette.accent"};
    for (std::size_t index = 0; index < campaign.palette.size(); ++index) {
        campaign.palette[index] = palette_value(json_object_array_get_idx(palette, index),
                                                palette_names[index]);
    }

    auto* chapters = member(root.get(), "chapters");
    if (json_object_get_type(chapters) != json_type_array) {
        invalid("chapters", "expected an array");
    }
    const auto chapter_count = json_object_array_length(chapters);
    if (chapter_count < 3 || chapter_count > 12) {
        invalid("chapters", "must contain between 3 and 12 chapters");
    }

    campaign.chapters.reserve(chapter_count);
    for (std::size_t index = 0; index < chapter_count; ++index) {
        auto* source = json_object_array_get_idx(chapters, index);
        const auto prefix = "chapters[" + std::to_string(index) + "]";
        check_fields(source, prefix, {"place", "intro", "foe", "choice_a", "choice_b", "outro",
                                      "hp", "power", "price"});
        Chapter chapter;
        chapter.place = string_value(member(source, "place"), prefix + ".place", 28);
        chapter.intro = string_value(member(source, "intro"), prefix + ".intro", 220);
        chapter.foe = string_value(member(source, "foe"), prefix + ".foe", 28);
        chapter.choice_a = string_value(member(source, "choice_a"), prefix + ".choice_a", 52);
        chapter.choice_b = string_value(member(source, "choice_b"), prefix + ".choice_b", 52);
        chapter.outro = string_value(member(source, "outro"), prefix + ".outro", 220);
        chapter.hp = integer_value(member(source, "hp"), prefix + ".hp", 1, 2000);
        chapter.power = integer_value(member(source, "power"), prefix + ".power", 1, 100);
        chapter.price = integer_value(member(source, "price"), prefix + ".price", 1, 100);
        campaign.chapters.push_back(std::move(chapter));
    }
    return campaign;
}

} // namespace content::data
