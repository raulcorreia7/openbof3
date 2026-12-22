#pragma once

#include <bof3/dialogue.hpp>

#include <algorithm>
#include <expected>
#include <initializer_list>
#include <string>
#include <string_view>
#include <toml++/toml.hpp>
#include <utility>
#include <vector>

namespace bof3::dialogue_toml {

using Error = std::string;

inline std::string child_path(std::string_view parent, std::string_view key) {
    return std::string(parent) + "." + std::string(key);
}

inline std::string element_path(std::string_view parent, usize index) {
    return std::string(parent) + "[" + std::to_string(index) + "]";
}

inline std::expected<void, Error> reject_unknown_keys(const toml::table& table, std::string_view path,
                                                      std::initializer_list<std::string_view> allowed) {
    for (const auto& entry : table) {
        const auto key = entry.first.str();
        if (std::ranges::find(allowed, key) == allowed.end()) {
            return std::unexpected(std::string(path) + ": unknown key '" + std::string(key) + "'");
        }
    }
    return {};
}

inline std::expected<std::string, Error> string_value(const toml::node& node, std::string_view where) {
    if (!node.is_string()) return std::unexpected(std::string(where) + ": expected a string");
    return std::string{*node.value_exact<std::string_view>()};
}

inline std::expected<i64, Error> integer_value(const toml::node& node, std::string_view where) {
    if (!node.is_integer()) return std::unexpected(std::string(where) + ": expected an integer");
    return *node.value_exact<i64>();
}

inline std::expected<bool, Error> boolean_value(const toml::node& node, std::string_view where) {
    if (!node.is_boolean()) return std::unexpected(std::string(where) + ": expected a boolean");
    return *node.value_exact<bool>();
}

inline std::expected<std::string, Error> required_string(const toml::table& table, std::string_view key,
                                                         std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    return string_value(*node, child_path(path, key));
}

inline std::expected<i64, Error> required_integer(const toml::table& table, std::string_view key,
                                                  std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    return integer_value(*node, child_path(path, key));
}

inline std::expected<std::string, Error> optional_string(const toml::table& table, std::string_view key,
                                                         std::string_view path, std::string_view fallback = {}) {
    const auto* node = table.get(key);
    if (!node) return std::string(fallback);
    return string_value(*node, child_path(path, key));
}

inline std::expected<const toml::array*, Error> required_array(const toml::table& table, std::string_view key,
                                                               std::string_view path) {
    const auto* node = table.get(key);
    if (!node) return std::unexpected(std::string(path) + ": missing required key '" + std::string(key) + "'");
    if (const auto* array = node->as_array()) return array;
    return std::unexpected(child_path(path, key) + ": expected an array");
}

template <typename T, typename Fn>
std::expected<std::vector<T>, Error> parse_array_entries(const toml::array& array, std::string_view where, Fn&& parse) {
    std::vector<T> out;
    out.reserve(array.size());
    for (usize i = 0; i < array.size(); ++i) {
        auto parsed = parse(array[i], element_path(where, i));
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        out.push_back(std::move(*parsed));
    }
    return out;
}

std::expected<std::vector<DialogueCondition>, Error> parse_conditions(const toml::table& table, std::string_view path);
std::expected<std::vector<DialogueEffect>, Error> parse_effects(const toml::table& table, std::string_view path);

} // namespace bof3::dialogue_toml
