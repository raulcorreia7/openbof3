#include <engine/core/vfs/path.hpp>

#include <algorithm>

using namespace core;

namespace io {
namespace {

constexpr unsigned char kAsciiLowercaseBit = 0x20u;
constexpr unsigned char kAsciiFirstPrintable = 0x20u;
constexpr unsigned char kAsciiDel = 0x7Fu;

bool IsSeparator(char c) {
    return c == '/' || c == '\\';
}

bool IsDrive(core::StrView path) {
    const auto letter = static_cast<unsigned char>(path.size() >= 2 ? path[0] : 0) | kAsciiLowercaseBit;
    return letter >= 'a' && letter <= 'z' && path[1] == ':';
}

bool IsForbidden(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < kAsciiFirstPrintable || byte == kAsciiDel || c == ':';
}

// Whether rest holds no component but empty and "." ones, so the component before it is the last.
bool OnlyDots(core::StrView rest) {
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
core::StrView StripVersion(core::StrView name) {
    const auto mark = name.rfind(';');
    if (mark == core::StrView::npos) return name;
    const auto digits = name.substr(mark + 1);
    if (digits.empty() || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) return name;
    name = name.substr(0, mark);
    if (name.size() > 1 && name.back() == '.') name.remove_suffix(1);
    return name;
}

bool IsInvalidComponentChar(char c) {
    return IsForbidden(c) || c == ';';
}

core::Expected<core::StrView, PathError> FileComponent(core::StrView component, bool strip) {
    if (component == "..") return std::unexpected(PathError::Traversal);
    if (strip) {
        component = StripVersion(component);
        if (component.empty() || component == "." || component == "..") return std::unexpected(PathError::Empty);
    }
    if (std::ranges::any_of(component, IsInvalidComponentChar)) return std::unexpected(PathError::InvalidCharacter);
    if (component.size() > kMaxComponentSize) return std::unexpected(PathError::TooLong);

    return component;
}

core::Expected<void, PathError> CheckRelativePath(core::StrView path, bool directory) {
    if (!directory && !path.empty() && IsSeparator(path.back())) return std::unexpected(PathError::Empty);
    if (path.size() > kMaxPathSize) return std::unexpected(PathError::TooLong);
    if ((!path.empty() && IsSeparator(path.front())) || IsDrive(path)) return std::unexpected(PathError::Absolute);
    return {};
}

core::Expected<core::StrView, PathError> NormalizeInto(core::StrView path, bool directory, core::Str& storage,
                                                       core::MutSpan<char> scratch = {}) {
    if (const auto valid = CheckRelativePath(path, directory); !valid) return std::unexpected(valid.error());

    // Neither case folding nor collapsing path components increases the original byte count.
    if (scratch.empty() || scratch.size() < path.size()) {
        storage.resize(path.size());
        scratch = storage;
    }
    auto next = scratch.begin();
    while (!path.empty()) {
        const auto end = std::ranges::find_if(path, IsSeparator) - path.begin();
        const auto component = path.substr(0, static_cast<usize>(end));
        path.remove_prefix(std::min(path.size(), static_cast<usize>(end) + 1));
        if (component.empty() || component == ".") continue;
        const auto name = FileComponent(component, !directory && OnlyDots(path));
        if (!name) return std::unexpected(name.error());
        if (next != scratch.begin()) *next++ = '/';
        next = std::ranges::transform(*name, next, FoldCase).out;
    }
    if (!directory && next == scratch.begin()) return std::unexpected(PathError::Empty);
    return core::StrView{scratch.begin(), next};
}

core::Expected<core::Str, PathError> NormalizeOwned(core::StrView path, bool directory) {
    core::Str result;
    const auto normalized = NormalizeInto(path, directory, result);
    if (!normalized) return std::unexpected(normalized.error());
    result.resize(normalized->size());
    return result;
}

} // namespace

core::Expected<core::Str, PathError> NormalizePath(core::StrView path) {
    return NormalizeOwned(path, false);
}

core::Expected<core::StrView, PathError> PathBuffer::Normalize(core::StrView path) & {
    return NormalizeInto(path, false, m_extended, m_local);
}

core::Expected<core::Str, PathError> NormalizeDirectory(core::StrView path) {
    return NormalizeOwned(path, true);
}

} // namespace io
