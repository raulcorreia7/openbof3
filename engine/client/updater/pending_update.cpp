#include <engine/client/updater/updater.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace client::updater {

namespace {

using core::c8;
using core::Expected;
using core::Str;
using core::StrView;
using core::u8;
using core::usize;

constexpr u8 kMinPrintableAscii = 0x20u;
constexpr u8 kAsciiCaseDelta = static_cast<u8>('a' - 'A');

[[nodiscard]] constexpr c8 ToLowerAsciiChar(c8 ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<c8>(static_cast<u8>(ch) + kAsciiCaseDelta) : ch;
}

[[nodiscard]] Str LowerAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const c8 ch : text) out.push_back(ToLowerAsciiChar(ch));
    return out;
}

[[nodiscard]] StrView TrimAscii(StrView text) noexcept {
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n')) {
        text.remove_prefix(1u);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
        text.remove_suffix(1u);
    }
    return text;
}

[[nodiscard]] bool ContainsPathTraversal(StrView path) noexcept {
    usize pos = 0u;
    while (pos <= path.size()) {
        const usize sep = path.find_first_of("/\\", pos);
        const StrView seg = sep == StrView::npos ? path.substr(pos) : path.substr(pos, sep - pos);
        if (seg == "..") return true;
        if (sep == StrView::npos) break;
        pos = sep + 1u;
    }
    return false;
}

[[nodiscard]] bool HasControlOrNul(StrView path) noexcept {
    return std::ranges::any_of(path, [](c8 ch) noexcept { return static_cast<u8>(ch) < kMinPrintableAscii; });
}

[[nodiscard]] Str NormalizeDirPath(StrView raw) {
    Str out{TrimAscii(raw)};
    std::ranges::replace(out, '\\', '/');
    Str collapsed;
    collapsed.reserve(out.size());
    bool prev_slash = false;
    for (const c8 ch : out) {
        if (ch == '/') {
            if (!prev_slash) collapsed.push_back('/');
            prev_slash = true;
        } else {
            collapsed.push_back(ch);
            prev_slash = false;
        }
    }
    while (collapsed.size() > 1u && collapsed.back() == '/') collapsed.pop_back();
    return collapsed;
}

[[nodiscard]] bool PathsEqualOrNested(StrView lhs, StrView rhs) noexcept {
    if (lhs == rhs) return true;
    const auto is_prefix_dir = [](StrView parent, StrView child) noexcept {
        if (parent == "/") return child.starts_with('/');
        return child.size() > parent.size() && child.starts_with(parent) && child[parent.size()] == '/';
    };
    return is_prefix_dir(lhs, rhs) || is_prefix_dir(rhs, lhs);
}

[[nodiscard]] Expected<void, Str> ValidateDirectoryField(StrView raw, StrView field_name) {
    const StrView trimmed = TrimAscii(raw);
    if (trimmed.empty()) return std::unexpected(std::format("pending update {} is empty", field_name));
    if (HasControlOrNul(trimmed)) {
        return std::unexpected(std::format("pending update {} contains invalid control characters", field_name));
    }
    if (ContainsPathTraversal(trimmed)) {
        return std::unexpected(std::format("pending update {} contains path traversal ('..')", field_name));
    }
    return {};
}

} // namespace

Str SerializePendingUpdateToml(const PendingUpdateRecord& record) {
    core::toml::Table table;
    table.Set("version", core::toml::Value{record.version});
    table.Set("tag", core::toml::Value{record.tag});
    table.Set("staging_dir", core::toml::Value{record.staging_dir});
    table.Set("backup_dir", core::toml::Value{record.backup_dir});
    table.Set("archive_sha256", core::toml::Value{LowerAscii(record.archive_sha256)});
    table.Set("apply_on_next_launch", core::toml::Value{record.apply_on_next_launch});
    table.Set("forced", core::toml::Value{record.forced});
    table.Set("channel",
              core::toml::Value{LowerAscii(record.channel.empty() ? kDefaultUpdateChannel : StrView{record.channel})});
    return core::toml::Serialize(table);
}

Expected<PendingUpdateRecord, Str> ParsePendingUpdateToml(StrView toml_text) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(std::format("pending update TOML parse error: {}", parsed.error()));

    const auto version = parsed->GetString("version");
    const auto staging_dir = parsed->GetString("staging_dir");
    const auto backup_dir = parsed->GetString("backup_dir");
    const auto archive_sha256 = parsed->GetString("archive_sha256");
    if (!version || !staging_dir || !backup_dir || !archive_sha256) {
        return std::unexpected(Str{"pending update record is missing required fields"});
    }

    PendingUpdateRecord out{};
    out.version = Str{*version};
    out.tag = Str{parsed->GetString("tag").value_or(StrView{})};
    out.staging_dir = Str{*staging_dir};
    out.backup_dir = Str{*backup_dir};
    out.archive_sha256 = LowerAscii(*archive_sha256);
    out.apply_on_next_launch = parsed->GetBool("apply_on_next_launch").value_or(false);
    out.forced = parsed->GetBool("forced").value_or(false);
    out.channel = LowerAscii(parsed->GetString("channel").value_or(kDefaultUpdateChannel));
    return out;
}

Expected<void, Str> ValidatePendingUpdate(const PendingUpdateRecord& record) {
    if (TrimAscii(record.version).empty()) {
        return std::unexpected(Str{"pending update version is empty"});
    }
    if (!IsValidUpdateChannel(record.channel)) {
        return std::unexpected(std::format("pending update has invalid channel '{}'", record.channel));
    }
    if (!IsValidSha256Hex(record.archive_sha256)) {
        return std::unexpected(Str{"pending update archive_sha256 must be a 64-character hex digest"});
    }
    if (auto res = ValidateDirectoryField(record.staging_dir, "staging_dir"); !res) return res;
    if (auto res = ValidateDirectoryField(record.backup_dir, "backup_dir"); !res) return res;

    const Str clean_staging = NormalizeDirPath(record.staging_dir);
    const Str clean_backup = NormalizeDirPath(record.backup_dir);
    if (PathsEqualOrNested(clean_staging, clean_backup)) {
        return std::unexpected(Str{"pending update staging_dir and backup_dir must not match or overlap"});
    }
    return {};
}

} // namespace client::updater
