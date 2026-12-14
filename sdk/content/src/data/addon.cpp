#include "content/data/addon.hpp"

#include <json-c/json.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>

namespace content::data {
namespace {

using Json = std::unique_ptr<json_object, decltype(&json_object_put)>;

[[noreturn]] void invalid(std::string_view field, std::string_view reason) {
    throw std::runtime_error("invalid addon field '" + std::string(field) + "': " +
                             std::string(reason));
}

class DuplicateKeyScanner {
public:
    explicit DuplicateKeyScanner(std::string_view input) : input_(input) {}

    void scan() {
        value();
        whitespace();
        if (position_ != input_.size()) {
            throw std::runtime_error("invalid addon JSON: trailing data");
        }
    }

private:
    void whitespace() {
        while (position_ < input_.size() &&
               (input_[position_] == ' ' || input_[position_] == '\t' ||
                input_[position_] == '\n' || input_[position_] == '\r')) {
            ++position_;
        }
    }

    std::string string_token() {
        const auto start = position_++;
        while (position_ < input_.size()) {
            if (input_[position_] == '\\') {
                position_ += 2;
                continue;
            }
            if (input_[position_++] == '"') {
                std::unique_ptr<json_tokener, decltype(&json_tokener_free)> tokener(
                    json_tokener_new(), &json_tokener_free);
                json_tokener_set_flags(tokener.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
                Json decoded(json_tokener_parse_ex(tokener.get(), input_.data() + start,
                                                   static_cast<int>(position_ - start)),
                             &json_object_put);
                if (!decoded || json_object_get_type(decoded.get()) != json_type_string) {
                    throw std::runtime_error("invalid addon JSON: malformed string");
                }
                return std::string(json_object_get_string(decoded.get()),
                                   static_cast<std::size_t>(json_object_get_string_len(decoded.get())));
            }
        }
        throw std::runtime_error("invalid addon JSON: unterminated string");
    }

    void object() {
        ++position_;
        whitespace();
        std::unordered_set<std::string> keys;
        if (input_[position_] == '}') {
            ++position_;
            return;
        }
        while (true) {
            whitespace();
            auto key = string_token();
            if (!keys.insert(key).second) {
                throw std::runtime_error("invalid addon JSON: duplicate key '" + key + "'");
            }
            whitespace();
            ++position_; // validated JSON guarantees ':' here
            value();
            whitespace();
            if (input_[position_++] == '}') return;
        }
    }

    void array() {
        ++position_;
        whitespace();
        if (input_[position_] == ']') {
            ++position_;
            return;
        }
        while (true) {
            value();
            whitespace();
            if (input_[position_++] == ']') return;
        }
    }

    void value() {
        whitespace();
        if (input_[position_] == '{') {
            object();
        } else if (input_[position_] == '[') {
            array();
        } else if (input_[position_] == '"') {
            (void)string_token();
        } else {
            while (position_ < input_.size() && input_[position_] != ',' &&
                   input_[position_] != ']' && input_[position_] != '}' &&
                   input_[position_] != ' ' && input_[position_] != '\t' &&
                   input_[position_] != '\n' && input_[position_] != '\r') {
                ++position_;
            }
        }
    }

    std::string_view input_;
    std::size_t position_ = 0;
};

json_object* member(json_object* object, const char* key) {
    json_object* value = nullptr;
    if (!json_object_object_get_ex(object, key, &value)) {
        invalid(key, "required field is missing");
    }
    return value;
}

} // namespace

Addon parse_addon(std::string_view json) {
    if (json.empty()) {
        throw std::runtime_error("invalid addon JSON: empty input");
    }
    if (json.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::runtime_error("addon JSON is too large");
    }
    std::unique_ptr<json_tokener, decltype(&json_tokener_free)> tokener(
        json_tokener_new(), &json_tokener_free);
    if (!tokener) {
        throw std::runtime_error("could not allocate JSON parser");
    }
    json_tokener_set_flags(tokener.get(), JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    Json root(json_tokener_parse_ex(tokener.get(), json.data(), static_cast<int>(json.size())),
              &json_object_put);
    if (json_tokener_get_error(tokener.get()) != json_tokener_success || !root ||
        json_object_get_type(root.get()) != json_type_object) {
        throw std::runtime_error("invalid addon JSON: expected an object");
    }
    auto consumed = json_tokener_get_parse_end(tokener.get());
    while (consumed < json.size() &&
           (json[consumed] == ' ' || json[consumed] == '\t' || json[consumed] == '\n' ||
            json[consumed] == '\r')) {
        ++consumed;
    }
    if (consumed != json.size()) {
        throw std::runtime_error("invalid addon JSON: trailing data");
    }
    DuplicateKeyScanner(json).scan();

    json_object_object_foreach(root.get(), key, value) {
        (void)value;
        if (std::string_view(key) != "version" && std::string_view(key) != "id" &&
            std::string_view(key) != "feature") {
            invalid("addon", "unknown field '" + std::string(key) + "'");
        }
    }

    auto* version = member(root.get(), "version");
    if (json_object_get_type(version) != json_type_int || json_object_get_int64(version) != 1) {
        invalid("version", "expected integer 1");
    }
    auto* id_json = member(root.get(), "id");
    if (json_object_get_type(id_json) != json_type_string) {
        invalid("id", "expected a string matching [a-z0-9-]{1,32}");
    }
    Addon addon;
    addon.id.assign(json_object_get_string(id_json),
                    static_cast<std::size_t>(json_object_get_string_len(id_json)));
    if (addon.id.empty() || addon.id.size() > 32) {
        invalid("id", "must match [a-z0-9-]{1,32}");
    }
    for (const char ch : addon.id) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) {
            invalid("id", "must match [a-z0-9-]{1,32}");
        }
    }
    auto* feature_json = member(root.get(), "feature");
    if (json_object_get_type(feature_json) != json_type_string) {
        invalid("feature", "expected 'forecast' or 'lighting'");
    }
    const std::string_view feature(json_object_get_string(feature_json),
                                   static_cast<std::size_t>(json_object_get_string_len(feature_json)));
    if (feature == "forecast") addon.feature = Feature::Forecast;
    else if (feature == "lighting") addon.feature = Feature::Lighting;
    else invalid("feature", "expected 'forecast' or 'lighting'");
    return addon;
}

} // namespace content::data
