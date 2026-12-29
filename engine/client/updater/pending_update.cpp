#include <engine/client/updater/updater.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <format>
#include <span>
#include <utility>
#include <vector>

namespace client::updater {

namespace {

using core::ByteSpan;
using core::c8;
using core::EqualsIgnoreCaseAscii;
using core::Expected;
using core::i64;
using core::IsAsciiAlpha;
using core::IsAsciiDigit;
using core::Opt;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::u32;
using core::u8;
using core::usize;

constexpr u8 kMinPrintableAscii = 0x20u;
constexpr u8 kHexAlphaBase = 10u;
constexpr u8 kNibbleShiftBits = 4u;
constexpr usize kHexCharsPerByte = 2u;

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
    usize start_idx = 0u;
    if (out.starts_with("//") && (out.size() == kHexCharsPerByte || out[kHexCharsPerByte] != '/')) {
        collapsed.append("//");
        start_idx = kHexCharsPerByte;
    }
    bool prev_slash = false;
    for (usize i = start_idx; i < out.size(); ++i) {
        const c8 ch = out[i];
        if (ch == '/') {
            if (!prev_slash) collapsed.push_back('/');
            prev_slash = true;
        } else {
            collapsed.push_back(ch);
            prev_slash = false;
        }
    }
    while (collapsed.size() > 1u && collapsed.back() == '/') {
        if (collapsed == "//") break;
        collapsed.pop_back();
    }
    return collapsed;
}

[[nodiscard]] bool IsWindowsPath(StrView normalized) noexcept {
    const bool is_drive = normalized.size() >= kHexCharsPerByte && IsAsciiAlpha(normalized[0]) &&
                          normalized[1] == ':' &&
                          (normalized.size() == kHexCharsPerByte || normalized[kHexCharsPerByte] == '/');
    return is_drive || normalized.starts_with("//");
}

[[nodiscard]] bool HasPrefixDir(StrView parent, StrView child, bool fold_case) noexcept {
    if (parent == "/") return child.starts_with('/');
    if (child.size() <= parent.size() || child[parent.size()] != '/') return false;
    const StrView prefix = child.substr(0u, parent.size());
    return fold_case ? EqualsIgnoreCaseAscii(prefix, parent) : (prefix == parent);
}

[[nodiscard]] bool PathsEqualOrNested(StrView lhs, StrView rhs) noexcept {
    const bool fold_case = IsWindowsPath(lhs) && IsWindowsPath(rhs);
    const bool equal = fold_case ? EqualsIgnoreCaseAscii(lhs, rhs) : (lhs == rhs);
    if (equal) return true;
    return HasPrefixDir(lhs, rhs, fold_case) || HasPrefixDir(rhs, lhs, fold_case);
}

[[nodiscard]] Opt<u8> HexNibble(c8 ch) noexcept {
    if (IsAsciiDigit(ch)) return static_cast<u8>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<u8>(ch - 'a' + kHexAlphaBase);
    if (ch >= 'A' && ch <= 'F') return static_cast<u8>(ch - 'A' + kHexAlphaBase);
    return std::nullopt;
}

[[nodiscard]] Expected<std::vector<core::byte>, Str> DecodeHexBytes(StrView hex) {
    if (hex.empty() || (hex.size() % kHexCharsPerByte) != 0u) {
        return std::unexpected(Str{"pending update signature_hex must be non-empty even-length hex"});
    }
    std::vector<core::byte> bytes;
    bytes.reserve(hex.size() / kHexCharsPerByte);
    for (usize i = 0u; i < hex.size(); i += kHexCharsPerByte) {
        const auto hi = HexNibble(hex[i]);
        const auto lo = HexNibble(hex[i + 1u]);
        if (!hi || !lo) return std::unexpected(Str{"pending update signature_hex contains non-hex characters"});
        bytes.push_back(static_cast<core::byte>((*hi << kNibbleShiftBits) | *lo));
    }
    return bytes;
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

[[nodiscard]] Expected<void, Str> ValidatePendingVersionAndAbi(const PendingUpdateRecord& record,
                                                               StrView current_version, Opt<u32> expected_abi_version,
                                                               bool allow_equal_version_repair) {
    if (!ParseVersion(current_version) || !ParseVersion(record.version)) {
        return std::unexpected(Str{"pending update or current version is invalid"});
    }
    const core::i32 cmp = CompareVersions(record.version, current_version);
    if (cmp < 0) {
        return std::unexpected(Str{"pending update version downgrade rejected"});
    }
    if (cmp == 0 && !allow_equal_version_repair) {
        return std::unexpected(Str{"pending update equal-version reinstall rejected without explicit repair opt-in"});
    }
    if (expected_abi_version.has_value() && record.abi_version != *expected_abi_version) {
        return std::unexpected(std::format("pending update abi_version {} does not match expected {}",
                                           record.abi_version, *expected_abi_version));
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
    table.Set("archive_sha256", core::toml::Value{ToLowerAscii(record.archive_sha256)});
    table.Set("apply_on_next_launch", core::toml::Value{record.apply_on_next_launch});
    table.Set("forced", core::toml::Value{record.forced});
    table.Set("channel", core::toml::Value{
                             ToLowerAscii(record.channel.empty() ? kDefaultUpdateChannel : StrView{record.channel})});
    if (!record.target_platform.empty()) table.Set("target_platform", core::toml::Value{record.target_platform});
    if (!record.component.empty()) table.Set("component", core::toml::Value{record.component});
    if (record.abi_version != 0u) table.Set("abi_version", core::toml::Value{static_cast<i64>(record.abi_version)});
    if (!record.signature_hex.empty())
        table.Set("signature_hex", core::toml::Value{ToLowerAscii(record.signature_hex)});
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
    out.archive_sha256 = ToLowerAscii(*archive_sha256);
    out.apply_on_next_launch = parsed->GetBool("apply_on_next_launch").value_or(false);
    out.forced = parsed->GetBool("forced").value_or(false);
    out.channel = ToLowerAscii(parsed->GetString("channel").value_or(kDefaultUpdateChannel));
    out.target_platform = Str{parsed->GetString("target_platform").value_or(StrView{})};
    out.component = Str{parsed->GetString("component").value_or(StrView{})};
    if (const auto abi = parsed->GetI64("abi_version")) {
        if (*abi < 0 || !std::in_range<u32>(*abi)) {
            return std::unexpected(Str{"pending update abi_version is out of range"});
        }
        out.abi_version = static_cast<u32>(*abi);
    }
    out.signature_hex = ToLowerAscii(parsed->GetString("signature_hex").value_or(StrView{}));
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

Expected<void, Str> ApplyPendingUpdate(const PendingUpdateRecord& record, StrView current_version,
                                       const UpdateSignatureVerifyFn& verify_signature,
                                       const ReadStagedBytesFn& read_staged_bytes, const ApplyStagedCommitFn& commit,
                                       Opt<u32> expected_abi_version, bool allow_equal_version_repair) {
    if (!verify_signature) {
        return std::unexpected(Str{"pending update apply disabled: missing trusted signature verifier"});
    }
    if (!read_staged_bytes || !commit) {
        return std::unexpected(Str{"pending update apply requires staged reader and commit callbacks"});
    }
    if (auto valid = ValidatePendingUpdate(record); !valid) return valid;
    if (auto ver_ok =
            ValidatePendingVersionAndAbi(record, current_version, expected_abi_version, allow_equal_version_repair);
        !ver_ok) {
        return ver_ok;
    }

    auto signature = DecodeHexBytes(record.signature_hex);
    if (!signature) return std::unexpected(std::move(signature.error()));

    const SignedUpdateMetadata metadata{
        .version = record.version,
        .target_platform = record.target_platform,
        .component = record.component,
        .abi_version = record.abi_version,
        .sha256_digest = record.archive_sha256,
    };
    const ByteSpan sig_span{signature->data(), signature->size()};
    if (auto sig_ok = VerifySignedUpdateMetadata(metadata, sig_span, verify_signature); !sig_ok) return sig_ok;

    auto staged_bytes = read_staged_bytes(record.staging_dir);
    if (!staged_bytes) return std::unexpected(std::move(staged_bytes.error()));

    const ByteSpan payload_span = std::as_bytes(std::span{staged_bytes->data(), staged_bytes->size()});
    if (!VerifySha256Hex(payload_span, record.archive_sha256)) {
        return std::unexpected(Str{"staged update bytes failed SHA-256 re-verification before apply"});
    }
    return commit(record, payload_span);
}

} // namespace client::updater
