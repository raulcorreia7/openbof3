#include <foundation/io/path.hpp>

#include <algorithm>
#include <iterator>

using namespace foundation::scalars;

namespace foundation::io {
namespace {

constexpr unsigned char kAsciiLowercaseBit = 0x20u;
constexpr unsigned char kAsciiFirstPrintable = 0x20u;
constexpr unsigned char kAsciiDel = 0x7Fu;

bool is_separator(char c) {
    return c == '/' || c == '\\';
}

bool is_drive(std::string_view path) {
    const auto letter = static_cast<unsigned char>(path.size() >= 2 ? path[0] : 0) | kAsciiLowercaseBit;
    return letter >= 'a' && letter <= 'z' && path[1] == ':';
}

bool is_forbidden(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < kAsciiFirstPrintable || byte == kAsciiDel || c == ':';
}

// Whether rest holds no component but empty and "." ones, so the component before it is the last.
bool only_dots(std::string_view rest) {
    while (!rest.empty()) {
        const auto end = static_cast<usize>(std::ranges::find_if(rest, is_separator) - rest.begin());
        if (const auto component = rest.substr(0, end); !component.empty() && component != ".") return false;
        rest.remove_prefix(std::min(rest.size(), end + 1));
    }
    return true;
}

char fold_case(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// Removes ";<digits>" and, when it was present, the '.' that ISO 9660 leaves on names without an extension.
std::string_view strip_version(std::string_view name) {
    const auto mark = name.rfind(';');
    if (mark == std::string_view::npos) return name;
    const auto digits = name.substr(mark + 1);
    if (digits.empty() || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) return name;
    name = name.substr(0, mark);
    if (name.size() > 1 && name.back() == '.') name.remove_suffix(1);
    return name;
}

bool is_invalid_component_char(char c) {
    return is_forbidden(c) || c == ';';
}

std::expected<void, path_error> append_component(std::string_view component, bool strip, std::string& result) {
    if (component == "..") return std::unexpected(path_error::traversal);
    if (strip) {
        component = strip_version(component);
        if (component.empty() || component == "." || component == "..") return std::unexpected(path_error::empty);
    }
    if (std::ranges::any_of(component, is_invalid_component_char))
        return std::unexpected(path_error::invalid_character);
    if (component.size() > max_component_size) return std::unexpected(path_error::too_long);

    if (!result.empty()) result += '/';
    std::ranges::transform(component, std::back_inserter(result), fold_case);
    return {};
}

std::expected<std::string, path_error> normalize(std::string_view path, bool directory) {
    if (path.size() > max_path_size) return std::unexpected(path_error::too_long);
    if ((!path.empty() && is_separator(path.front())) || is_drive(path)) return std::unexpected(path_error::absolute);

    std::string result;
    result.reserve(path.size());
    while (!path.empty()) {
        const auto end = std::ranges::find_if(path, is_separator) - path.begin();
        const auto component = path.substr(0, static_cast<usize>(end));
        path.remove_prefix(std::min(path.size(), static_cast<usize>(end) + 1));
        if (component.empty() || component == ".") continue;
        if (const auto ok = append_component(component, !directory && only_dots(path), result); !ok)
            return std::unexpected(ok.error());
    }
    if (!directory && result.empty()) return std::unexpected(path_error::empty);
    return result;
}

} // namespace

std::expected<std::string, path_error> normalize_path(std::string_view path) {
    if (!path.empty() && is_separator(path.back())) return std::unexpected(path_error::empty);
    return normalize(path, false);
}

std::expected<std::string, path_error> normalize_directory(std::string_view path) {
    return normalize(path, true);
}

} // namespace foundation::io
