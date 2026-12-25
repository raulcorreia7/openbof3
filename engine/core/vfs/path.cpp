#include <engine/core/vfs/path.hpp>

#include <algorithm>
#include <iterator>

using namespace core;

namespace io {
namespace {

constexpr unsigned char kAsciiLowercaseBit = 0x20u;
constexpr unsigned char kAsciiFirstPrintable = 0x20u;
constexpr unsigned char kAsciiDel = 0x7Fu;

bool IsSeparator(char c) {
    return c == '/' || c == '\\';
}

bool IsDrive(std::string_view path) {
    const auto letter = static_cast<unsigned char>(path.size() >= 2 ? path[0] : 0) | kAsciiLowercaseBit;
    return letter >= 'a' && letter <= 'z' && path[1] == ':';
}

bool IsForbidden(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < kAsciiFirstPrintable || byte == kAsciiDel || c == ':';
}

// Whether rest holds no component but empty and "." ones, so the component before it is the last.
bool OnlyDots(std::string_view rest) {
    while (!rest.empty()) {
        const auto end = static_cast<usize>(std::ranges::find_if(rest, IsSeparator) - rest.begin());
        if (const auto component = rest.substr(0, end); !component.empty() && component != ".") return false;
        rest.remove_prefix(std::min(rest.size(), end + 1));
    }
    return true;
}

char FoldCase(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// Removes ";<digits>" and, when it was present, the '.' that ISO 9660 leaves on names without an extension.
std::string_view StripVersion(std::string_view name) {
    const auto mark = name.rfind(';');
    if (mark == std::string_view::npos) return name;
    const auto digits = name.substr(mark + 1);
    if (digits.empty() || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) return name;
    name = name.substr(0, mark);
    if (name.size() > 1 && name.back() == '.') name.remove_suffix(1);
    return name;
}

bool IsInvalidComponentChar(char c) {
    return IsForbidden(c) || c == ';';
}

std::expected<void, PathError> AppendComponent(std::string_view component, bool strip, std::string& result) {
    if (component == "..") return std::unexpected(PathError::Traversal);
    if (strip) {
        component = StripVersion(component);
        if (component.empty() || component == "." || component == "..") return std::unexpected(PathError::Empty);
    }
    if (std::ranges::any_of(component, IsInvalidComponentChar)) return std::unexpected(PathError::InvalidCharacter);
    if (component.size() > kMaxComponentSize) return std::unexpected(PathError::TooLong);

    if (!result.empty()) result += '/';
    std::ranges::transform(component, std::back_inserter(result), FoldCase);
    return {};
}

std::expected<std::string, PathError> Normalize(std::string_view path, bool directory) {
    if (path.size() > kMaxPathSize) return std::unexpected(PathError::TooLong);
    if ((!path.empty() && IsSeparator(path.front())) || IsDrive(path)) return std::unexpected(PathError::Absolute);

    std::string result;
    result.reserve(path.size());
    while (!path.empty()) {
        const auto end = std::ranges::find_if(path, IsSeparator) - path.begin();
        const auto component = path.substr(0, static_cast<usize>(end));
        path.remove_prefix(std::min(path.size(), static_cast<usize>(end) + 1));
        if (component.empty() || component == ".") continue;
        if (const auto ok = AppendComponent(component, !directory && OnlyDots(path), result); !ok)
            return std::unexpected(ok.error());
    }
    if (!directory && result.empty()) return std::unexpected(PathError::Empty);
    return result;
}

} // namespace

std::expected<std::string, PathError> NormalizePath(std::string_view path) {
    if (!path.empty() && IsSeparator(path.back())) return std::unexpected(PathError::Empty);
    return Normalize(path, false);
}

std::expected<std::string, PathError> NormalizeDirectory(std::string_view path) {
    return Normalize(path, true);
}

} // namespace io
