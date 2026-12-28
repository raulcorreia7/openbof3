#include <engine/client/updater/updater.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <utility>

namespace client::updater {

namespace {

using core::ByteSpan;
using core::c8;
using core::Expected;
using core::i32;
using core::i64;
using core::IsAsciiDigit;
using core::IsAsciiHex;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr usize kMaxVersionParts = 4u;
constexpr usize kMaxTagChars = 64u;
constexpr usize kMaxAtomEntries = 64u;
constexpr usize kMinPrTagLen = 4u;
constexpr usize kPrTagPrefixLen = 2u;
constexpr usize kPrTagAffixLen = 3u;
constexpr usize kMinHexTokenLen = 7u;
constexpr usize kEllipsisLen = 3u;
constexpr usize kMaxComponentPathChars = 512u;
constexpr usize kMaxComponentIdChars = 64u;
constexpr u8 kMinPrintableAscii = 0x20u;
constexpr u8 kUtf8ContMask = 0xC0u;
constexpr u8 kUtf8ContTag = 0x80u;
constexpr usize kXmlAmpSkip = 4u;
constexpr usize kXmlLtGtSkip = 3u;
constexpr usize kXmlQuotSkip = 5u;
constexpr usize kXmlNumAposSkip = 4u;
constexpr usize kXmlNamedAposSkip = 5u;
constexpr usize kXmlEntryPrefixLen = 6u;
constexpr usize kXmlEntryCloseLen = 8u;
constexpr usize kMinAssetPrefixLen = 2u;
constexpr u8 kHexAlphaBase = 10u;
constexpr u8 kNibbleShiftBits = 4u;
constexpr usize kHexCharsPerByte = 2u;

[[nodiscard]] bool HasControlChars(StrView text) noexcept {
    return std::ranges::any_of(text, [](c8 ch) noexcept { return static_cast<u8>(ch) < kMinPrintableAscii; });
}

[[nodiscard]] u8 HexNibbleUnchecked(c8 ch) noexcept {
    if (IsAsciiDigit(ch)) return static_cast<u8>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<u8>(ch - 'a' + kHexAlphaBase);
    return static_cast<u8>(ch - 'A' + kHexAlphaBase);
}

[[nodiscard]] Opt<core::SHA256Digest> ParseSha256Digest(StrView hex) noexcept {
    if (!IsValidSha256Hex(hex)) return std::nullopt;
    core::SHA256Digest out{};
    for (usize i = 0u; i < out.size(); ++i) {
        const u8 hi = HexNibbleUnchecked(hex[i * kHexCharsPerByte]);
        const u8 lo = HexNibbleUnchecked(hex[i * kHexCharsPerByte + 1u]);
        out[i] = static_cast<u8>((hi << kNibbleShiftBits) | lo);
    }
    return out;
}

[[nodiscard]] bool ConstantTimeDigestEqual(const core::SHA256Digest& lhs, const core::SHA256Digest& rhs) noexcept {
    u8 diff = 0u;
    for (usize i = 0u; i < lhs.size(); ++i) diff |= static_cast<u8>(lhs[i] ^ rhs[i]);
    return diff == 0u;
}

[[nodiscard]] bool IsXmlTagDelimiter(c8 ch) noexcept {
    return ch == '>' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '/';
}

[[nodiscard]] Opt<usize> FindXmlTagEnd(StrView xml, usize start_pos) noexcept {
    c8 quote = '\0';
    for (usize i = start_pos; i < xml.size(); ++i) {
        const c8 ch = xml[i];
        if (quote != '\0') {
            if (ch == quote) quote = '\0';
        } else if (ch == '"' || ch == '\'') {
            quote = ch;
        } else if (ch == '>') {
            return i;
        }
    }
    return std::nullopt;
}

[[nodiscard]] Opt<StrView> NextAtomEntryBlock(StrView xml, usize& pos) noexcept {
    while (pos < xml.size()) {
        const usize start = xml.find("<entry", pos);
        if (start == StrView::npos) return std::nullopt;
        const usize after_name = start + kXmlEntryPrefixLen;
        if (after_name >= xml.size() || !IsXmlTagDelimiter(xml[after_name])) {
            pos = after_name;
            continue;
        }
        const auto gt = FindXmlTagEnd(xml, after_name);
        if (!gt) return std::nullopt;
        if (*gt > after_name && xml[*gt - 1u] == '/') {
            pos = *gt + 1u;
            continue;
        }
        const usize end = xml.find("</entry>", *gt + 1u);
        if (end == StrView::npos) return std::nullopt;
        pos = end + kXmlEntryCloseLen;
        return xml.substr(*gt + 1u, end - (*gt + 1u));
    }
    return std::nullopt;
}

[[nodiscard]] Expected<void, Str> ValidateFetchResponse(const UpdateFetchResponse& resp, usize max_bytes,
                                                        bool allow_custom_source) {
    if (resp.truncated) return std::unexpected(Str{"update response was truncated"});
    if (resp.body.size() > max_bytes) {
        return std::unexpected(std::format("update response exceeded max_bytes limit ({})", max_bytes));
    }
    if (resp.expected_size.has_value() && static_cast<u64>(resp.body.size()) != *resp.expected_size) {
        return std::unexpected(Str{"update response size mismatch"});
    }
    for (const Str& hop : resp.redirect_chain) {
        if (!IsAllowedUpdateUrl(hop, allow_custom_source)) {
            return std::unexpected(std::format("update redirect URL is not allowed: '{}'", hop));
        }
    }
    if (!resp.final_url.empty() && !IsAllowedUpdateUrl(resp.final_url, allow_custom_source)) {
        return std::unexpected(std::format("update final URL is not allowed: '{}'", resp.final_url));
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ValidateReleaseUrls(const ReleaseInfo& info, bool allow_custom_source) {
    if (!info.checksum_url.empty() && !IsAllowedUpdateUrl(info.checksum_url, allow_custom_source)) {
        return std::unexpected(std::format("release checksum URL is not allowed: '{}'", info.checksum_url));
    }
    if (info.matched_asset.has_value() && !IsAllowedUpdateUrl(info.matched_asset->download_url, allow_custom_source)) {
        return std::unexpected(
            std::format("release asset download URL is not allowed: '{}'", info.matched_asset->download_url));
    }
    for (const ReleaseAsset& asset : info.assets) {
        if (!IsAllowedUpdateUrl(asset.download_url, allow_custom_source)) {
            return std::unexpected(std::format("release asset URL is not allowed: '{}'", asset.download_url));
        }
    }
    return {};
}

using InternalFetchFn = std::function<Expected<UpdateFetchResponse, Str>(StrView url, usize max_bytes)>;

[[nodiscard]] StrView TrimHorizontalSpace(StrView text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1u);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1u);
    return text;
}

[[nodiscard]] StrView StripLeadingV(StrView text) noexcept {
    if (text.starts_with('v') || text.starts_with('V')) text.remove_prefix(1u);
    return text;
}

[[nodiscard]] bool ParseU32Strict(StrView text, u32& out) noexcept {
    if (text.empty()) return false;
    for (const c8 ch : text) {
        if (!IsAsciiDigit(ch)) return false;
    }
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && ptr == text.data() + text.size();
}

[[nodiscard]] bool ParseU64Strict(StrView text, u64& out) noexcept {
    if (text.empty()) return false;
    for (const c8 ch : text) {
        if (!IsAsciiDigit(ch)) return false;
    }
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && ptr == text.data() + text.size();
}

[[nodiscard]] StrView NextDotSegment(StrView& rest) noexcept {
    const usize dot = rest.find('.');
    const StrView seg = rest.substr(0u, dot);
    rest = dot == StrView::npos ? StrView{} : rest.substr(dot + 1u);
    return seg;
}

[[nodiscard]] i32 ComparePrereleaseSegment(StrView lhs, StrView rhs) noexcept {
    u64 lnum = 0u;
    u64 rnum = 0u;
    const bool lhs_num = ParseU64Strict(lhs, lnum);
    const bool rhs_num = ParseU64Strict(rhs, rnum);
    if (lhs_num && rhs_num) {
        if (lnum != rnum) return lnum < rnum ? -1 : 1;
        return 0;
    }
    if (lhs_num != rhs_num) return lhs_num ? -1 : 1;
    if (lhs == rhs) return 0;
    return lhs < rhs ? -1 : 1;
}

[[nodiscard]] i32 ComparePrerelease(StrView lhs, StrView rhs) noexcept {
    if (lhs == rhs) return 0;
    if (lhs.empty()) return 1;
    if (rhs.empty()) return -1;
    while (!lhs.empty() && !rhs.empty()) {
        const i32 cmp = ComparePrereleaseSegment(NextDotSegment(lhs), NextDotSegment(rhs));
        if (cmp != 0) return cmp;
    }
    if (lhs.empty() && rhs.empty()) return 0;
    return lhs.empty() ? -1 : 1;
}

[[nodiscard]] bool LooksLikeHexToken(StrView token, usize min_len) noexcept {
    return token.size() >= min_len && std::ranges::all_of(token, IsAsciiHex);
}

[[nodiscard]] StrView TrimTokenAffixes(StrView tok) noexcept {
    while (!tok.empty() && (tok.front() == '`' || tok.front() == '(' || tok.front() == '[')) {
        tok.remove_prefix(1u);
    }
    while (!tok.empty() &&
           (tok.back() == '`' || tok.back() == ')' || tok.back() == ']' || tok.back() == ',' || tok.back() == '.')) {
        tok.remove_suffix(1u);
    }
    return tok;
}

[[nodiscard]] bool ContainsTechnicalNoise(StrView line) noexcept {
    constexpr std::array<StrView, 10u> kNoiseMarkers = {
        "SHA256", "sha256", "SHA-256", "Full Changelog", "http://", "https://", "sbom.spdx", ".tar.gz", ".zip", ".apk",
    };
    return std::ranges::any_of(kNoiseMarkers, [line](StrView marker) { return line.find(marker) != StrView::npos; });
}

[[nodiscard]] bool IsPrTagToken(StrView tok) noexcept {
    while (!tok.empty() && (tok.back() == ',' || tok.back() == '.' || tok.back() == ';')) {
        tok.remove_suffix(1u);
    }
    if (tok.size() < kMinPrTagLen || !tok.starts_with("(#") || tok.back() != ')') return false;
    const StrView digits = tok.substr(kPrTagPrefixLen, tok.size() - kPrTagAffixLen);
    return !digits.empty() && std::ranges::all_of(digits, IsAsciiDigit);
}

[[nodiscard]] bool ShouldSkipChangelogToken(StrView tok) noexcept {
    if (tok.empty() || IsPrTagToken(tok)) return true;
    const StrView core_tok = TrimTokenAffixes(tok);
    return LooksLikeHexToken(core_tok, kMinHexTokenLen) && std::ranges::any_of(core_tok, IsAsciiDigit);
}

[[nodiscard]] StrView NextSpaceToken(StrView& rest) noexcept {
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1u);
    if (rest.empty()) return {};
    const usize end = rest.find_first_of(" \t");
    const StrView tok = rest.substr(0u, end);
    rest = end == StrView::npos ? StrView{} : rest.substr(end);
    return tok;
}

[[nodiscard]] Str CleanChangelogLine(StrView line, bool& had_bullet) {
    had_bullet = false;
    line = TrimHorizontalSpace(line);
    if (line.starts_with("- ") || line.starts_with("* ")) {
        had_bullet = true;
        line.remove_prefix(kMinAssetPrefixLen);
    }
    Str cleaned;
    cleaned.reserve(line.size());
    for (StrView tok = NextSpaceToken(line); !tok.empty(); tok = NextSpaceToken(line)) {
        if (ShouldSkipChangelogToken(tok)) continue;
        if (!cleaned.empty()) cleaned.push_back(' ');
        cleaned.append(tok);
    }
    return cleaned;
}

[[nodiscard]] Str FormatChangelogLine(StrView line) {
    bool had_bullet = false;
    if (line.starts_with('#')) {
        while (!line.empty() && (line.front() == '#' || line.front() == ' ')) line.remove_prefix(1u);
        return CleanChangelogLine(line, had_bullet);
    }
    const Str item = CleanChangelogLine(line, had_bullet);
    if (item.empty()) return {};
    return had_bullet ? (Str{"- "} + item) : item;
}

[[nodiscard]] Str TruncateUtf8Ellipsis(StrView src, usize max_chars) {
    if (src.size() <= max_chars) return Str{src};
    if (max_chars <= kEllipsisLen) return Str{src.substr(0u, max_chars)};
    usize cut = max_chars - kEllipsisLen;
    while (cut > 0u && (static_cast<u8>(src[cut]) & kUtf8ContMask) == kUtf8ContTag) --cut;
    Str out{src.substr(0u, cut)};
    out.append("...");
    return out;
}

[[nodiscard]] bool AppendChangelogLine(Str& out, StrView formatted, usize max_chars) {
    const usize add_len = (out.empty() ? 0u : 1u) + formatted.size();
    if (max_chars > 0u && out.size() + add_len > max_chars) {
        if (out.empty()) out = TruncateUtf8Ellipsis(formatted, max_chars);
        return false;
    }
    if (!out.empty()) out.push_back('\n');
    out.append(formatted);
    return true;
}

[[nodiscard]] StrView TakeNextLine(StrView text, usize& pos) noexcept {
    const usize end = text.find('\n', pos);
    StrView line = end == StrView::npos ? text.substr(pos) : text.substr(pos, end - pos);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1u);
    pos = end == StrView::npos ? text.size() : end + 1u;
    return line;
}

[[nodiscard]] bool SafeRepoPart(StrView part) noexcept {
    if (part.empty() || part == "." || part == ".." || part.front() == '-' || part.back() == '-') return false;
    return std::ranges::all_of(part, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || IsAsciiDigit(ch) || ch == '-' || ch == '_' ||
               ch == '.';
    });
}

[[nodiscard]] bool ValidReleaseTag(StrView tag) noexcept {
    if (tag.empty() || tag.size() > kMaxTagChars) return false;
    return std::ranges::all_of(tag, [](c8 ch) noexcept {
        return IsAsciiDigit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '.' || ch == '-' ||
               ch == '_' || ch == '+';
    });
}

[[nodiscard]] bool IsChecksumAssetName(StrView lower_name) noexcept {
    return lower_name == "sha256sums" || lower_name == "sha256sums.txt" || lower_name.ends_with(".sha256") ||
           lower_name.ends_with(".sig") || lower_name.ends_with(".asc");
}

[[nodiscard]] Opt<StrView> JsonString(const core::json::Value& obj, StrView key) noexcept {
    const core::json::Value* field = obj.find(key);
    return field != nullptr ? field->AsString() : std::nullopt;
}

[[nodiscard]] bool JsonBool(const core::json::Value& obj, StrView key) noexcept {
    const core::json::Value* field = obj.find(key);
    return field != nullptr && field->AsBool().value_or(false);
}

[[nodiscard]] const core::json::Value* SelectReleaseObject(const core::json::Value& root, StrView channel) noexcept {
    if (root.IsObject()) {
        if (JsonBool(root, "draft")) return nullptr;
        if (channel == "stable" && JsonBool(root, "prerelease")) return nullptr;
        return &root;
    }
    const auto* arr = root.AsArray();
    if (arr == nullptr) return nullptr;
    const core::json::Value* fallback = nullptr;
    for (const core::json::Value& obj : *arr) {
        if (!obj.IsObject() || JsonBool(obj, "draft")) continue;
        const bool is_pre = JsonBool(obj, "prerelease");
        if (channel == "stable" && is_pre) continue;
        if (fallback == nullptr) fallback = &obj;
        if (channel == "dev" || channel == "prerelease" || (channel == "beta" && is_pre)) return &obj;
    }
    return fallback;
}

void PopulateAssetsFromJson(const core::json::Value& release_obj, StrView target_substr, ReleaseInfo& out) {
    const core::json::Value* assets_val = release_obj.find("assets");
    const auto* assets = assets_val != nullptr ? assets_val->AsArray() : nullptr;
    if (assets == nullptr) return;
    const Str lower_target = ToLowerAscii(target_substr);
    for (const core::json::Value& item : *assets) {
        const auto name = JsonString(item, "name");
        const auto url = JsonString(item, "browser_download_url");
        if (!name || name->empty() || !url || url->empty()) continue;
        const core::json::Value* size_val = item.find("size");
        ReleaseAsset asset{
            .name = Str{*name},
            .download_url = Str{*url},
            .size = size_val != nullptr ? size_val->AsU64().value_or(0u) : 0u,
        };
        const Str lower_name = ToLowerAscii(asset.name);
        if (out.checksum_url.empty() && (lower_name == "sha256sums.txt" || lower_name == "sha256sums")) {
            out.checksum_url = asset.download_url;
        }
        if (!out.matched_asset.has_value() && !lower_target.empty() && !IsChecksumAssetName(lower_name) &&
            lower_name.find(lower_target) != Str::npos) {
            out.matched_asset = asset;
        }
        out.assets.push_back(std::move(asset));
    }
}

[[nodiscard]] Str UnescapeBasicXml(StrView text) {
    Str out;
    out.reserve(text.size());
    for (usize i = 0u; i < text.size(); ++i) {
        if (text[i] == '&') {
            const StrView tail = text.substr(i);
            if (tail.starts_with("&amp;")) {
                out.push_back('&');
                i += kXmlAmpSkip;
                continue;
            }
            if (tail.starts_with("&lt;")) {
                out.push_back('<');
                i += kXmlLtGtSkip;
                continue;
            }
            if (tail.starts_with("&gt;")) {
                out.push_back('>');
                i += kXmlLtGtSkip;
                continue;
            }
            if (tail.starts_with("&quot;")) {
                out.push_back('"');
                i += kXmlQuotSkip;
                continue;
            }
            if (tail.starts_with("&#39;") || tail.starts_with("&apos;")) {
                out.push_back('\'');
                i += tail.starts_with("&#39;") ? kXmlNumAposSkip : kXmlNamedAposSkip;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

[[nodiscard]] Opt<StrView> ExtractXmlElement(StrView block, StrView tag_name) noexcept {
    Str open_prefix = "<";
    open_prefix.append(tag_name);
    usize search_pos = 0u;
    while (search_pos < block.size()) {
        const usize start = block.find(open_prefix, search_pos);
        if (start == StrView::npos) return std::nullopt;
        const usize after_name = start + open_prefix.size();
        if (after_name >= block.size()) return std::nullopt;
        const c8 boundary = block[after_name];
        if (!IsXmlTagDelimiter(boundary) || boundary == '/') {
            search_pos = after_name;
            continue;
        }
        const auto gt = FindXmlTagEnd(block, after_name);
        if (!gt) return std::nullopt;
        Str close_tag = "</";
        close_tag.append(tag_name);
        close_tag.push_back('>');
        const usize end = block.find(close_tag, *gt + 1u);
        if (end == StrView::npos) return std::nullopt;
        return TrimAscii(block.substr(*gt + 1u, end - (*gt + 1u)));
    }
    return std::nullopt;
}

[[nodiscard]] Opt<StrView> ExtractAtomEntryTag(StrView entry) noexcept {
    constexpr StrView kTagMarker = "/releases/tag/";
    if (const usize marker = entry.find(kTagMarker); marker != StrView::npos) {
        const usize start = marker + kTagMarker.size();
        const usize end = entry.find_first_of("\"'<>?# \t\r\n", start);
        const StrView tag = end == StrView::npos ? entry.substr(start) : entry.substr(start, end - start);
        if (ValidReleaseTag(tag)) return tag;
    }
    if (const auto id = ExtractXmlElement(entry, "id")) {
        const usize slash = id->rfind('/');
        if (slash != StrView::npos && slash + 1u < id->size()) {
            const StrView tag = id->substr(slash + 1u);
            if (ValidReleaseTag(tag)) return tag;
        }
    }
    return std::nullopt;
}

[[nodiscard]] Str DefaultFeedUrl(StrView repository, StrView channel) {
    if (channel == "prerelease") return std::format("https://api.github.com/repos/{}/releases?per_page=1", repository);
    if (channel == "beta" || channel == "dev") {
        return std::format("https://api.github.com/repos/{}/releases?per_page=10", repository);
    }
    return std::format("https://api.github.com/repos/{}/releases/latest", repository);
}

[[nodiscard]] Str DefaultDownloadBase(StrView repository) {
    return std::format("https://github.com/{}/releases/download/", repository);
}

[[nodiscard]] Str NormalizeDownloadBase(StrView raw, StrView repository) {
    Str base;
    if (!raw.empty()) {
        base = Str{TrimAscii(raw)};
    } else if (!repository.empty()) {
        base = DefaultDownloadBase(repository);
    }
    if (!base.empty() && !base.ends_with('/')) base.push_back('/');
    return base;
}

[[nodiscard]] Opt<ReleaseInfo> ParseAtomEntry(StrView entry, StrView tag_prefix, StrView channel) {
    const auto tag = ExtractAtomEntryTag(entry);
    if (!tag) return std::nullopt;
    if (!tag_prefix.empty() && !tag->starts_with(tag_prefix)) return std::nullopt;
    const StrView version_part = tag_prefix.empty() ? StripLeadingV(*tag) : tag->substr(tag_prefix.size());
    const auto parsed_ver = ParseVersion(version_part);
    if (!parsed_ver) return std::nullopt;
    const bool is_pre = parsed_ver->IsPrerelease();
    if (channel == "stable" && is_pre) return std::nullopt;
    ReleaseInfo info{};
    info.tag = Str{*tag};
    info.version = Str{StripLeadingV(version_part)};
    info.prerelease = is_pre;
    if (const auto raw_title = ExtractXmlElement(entry, "title")) info.title = UnescapeBasicXml(*raw_title);
    if (const auto raw_content = ExtractXmlElement(entry, "content")) info.notes = UnescapeBasicXml(*raw_content);
    return info;
}

[[nodiscard]] bool ShouldTryAtomFallback(const UpdateFetchResponse& resp, const UpdateSourceConfig& config,
                                         StrView repository) noexcept {
    if (!config.feed_url.empty() || repository.empty()) return false;
    return !resp.ok || resp.status_code == kHttpStatusForbidden || resp.status_code == kHttpStatusTooManyRequests;
}

[[nodiscard]] bool TryAtomFallback(const UpdateSourceConfig& config, StrView repository, StrView channel,
                                   StrView download_base, StrView current_version, const InternalFetchFn& fetch,
                                   UpdateCheckResult& out) {
    const Str atom_url = std::format("https://github.com/{}/releases.atom", repository);
    if (!IsAllowedUpdateUrl(atom_url, config.allow_custom_source)) return false;
    auto atom_resp = fetch(atom_url, kDefaultMaxMetadataBytes);
    if (!atom_resp) {
        out.error = std::move(atom_resp.error());
        return true;
    }
    if (!atom_resp->ok) return false;
    auto parsed = ParseReleasesAtomXml(atom_resp->body, config.tag_prefix, channel);
    if (!parsed) return false;
    if (parsed->checksum_url.empty() && !download_base.empty()) {
        parsed->checksum_url = std::format("{}{}/SHA256SUMS.txt", download_base, parsed->tag);
    }
    if (auto url_ok = ValidateReleaseUrls(*parsed, config.allow_custom_source); !url_ok) {
        out.error = std::move(url_ok.error());
        return true;
    }
    out.release = std::move(*parsed);
    out.formatted_changelog = FormatPlayerChangelog(out.release.notes);
    out.update_available = CompareVersions(out.release.version, current_version) > 0;
    out.used_atom_fallback = true;
    out.ok = true;
    return true;
}

[[nodiscard]] UpdateCheckResult RunUpdateCheck(const UpdateSourceConfig& config, StrView current_version,
                                               const InternalFetchFn& fetch) {
    UpdateCheckResult out{};
    out.current_version = Str{TrimAscii(current_version)};
    const Str channel = config.channel.empty() ? Str{kDefaultUpdateChannel} : ToLowerAscii(TrimAscii(config.channel));
    if (!IsValidUpdateChannel(channel)) {
        out.error = std::format("invalid update channel '{}'", channel);
        return out;
    }
    const Str repo = Str{TrimAscii(config.repository)};
    const Str custom_feed = Str{TrimAscii(config.feed_url)};
    if (custom_feed.empty() && !IsValidRepositorySlug(repo)) {
        out.error = std::format("invalid update repository '{}'", repo);
        return out;
    }
    if (!custom_feed.empty() && !config.allow_custom_source) {
        out.error = "custom feed_url requires allow_custom_source = true";
        return out;
    }
    const Str feed_url = custom_feed.empty() ? DefaultFeedUrl(repo, channel) : custom_feed;
    const Str download_base = NormalizeDownloadBase(config.download_base, repo);
    if (!IsAllowedUpdateUrl(feed_url, config.allow_custom_source) ||
        (!download_base.empty() && !IsAllowedUpdateUrl(download_base, config.allow_custom_source))) {
        out.error = "update source URL is not allowed";
        return out;
    }

    auto resp = fetch(feed_url, kDefaultMaxMetadataBytes);
    if (!resp) {
        out.error = std::move(resp.error());
        return out;
    }
    if (ShouldTryAtomFallback(*resp, config, repo)) {
        if (TryAtomFallback(config, repo, channel, download_base, out.current_version, fetch, out)) return out;
        out.error =
            resp->error.empty() ? std::format("release check failed (HTTP {})", resp->status_code) : resp->error;
        return out;
    }
    if (!resp->ok) {
        out.error =
            resp->error.empty() ? std::format("release check failed (HTTP {})", resp->status_code) : resp->error;
        return out;
    }

    const Str target = ToLowerAscii(TrimAscii(config.target));
    const StrView target_substr = (target.empty() || target == kDefaultUpdateTarget) ? StrView{} : StrView{target};
    auto parsed = ParseGitHubReleaseJson(resp->body, target_substr, channel, config.allow_custom_source);
    if (!parsed) {
        out.error = std::move(parsed.error());
        return out;
    }
    if (parsed->checksum_url.empty() && !download_base.empty()) {
        parsed->checksum_url = std::format("{}{}/SHA256SUMS.txt", download_base, parsed->tag);
    }
    if (auto url_ok = ValidateReleaseUrls(*parsed, config.allow_custom_source); !url_ok) {
        out.error = std::move(url_ok.error());
        return out;
    }
    out.release = std::move(*parsed);
    out.formatted_changelog = FormatPlayerChangelog(out.release.notes);
    out.update_available = CompareVersions(out.release.version, out.current_version) > 0;
    out.ok = true;
    return out;
}

[[nodiscard]] bool IsSafeRelativePath(StrView raw) noexcept {
    if (raw.empty() || raw.size() > kMaxComponentPathChars || raw.front() == '/' || raw.front() == '\\' ||
        raw.find(':') != StrView::npos || raw.find('\0') != StrView::npos) {
        return false;
    }
    if (std::ranges::any_of(raw, [](c8 ch) noexcept { return static_cast<u8>(ch) < kMinPrintableAscii; })) {
        return false;
    }
    usize pos = 0u;
    while (pos <= raw.size()) {
        const usize sep = raw.find_first_of("/\\", pos);
        const StrView seg = sep == StrView::npos ? raw.substr(pos) : raw.substr(pos, sep - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (sep == StrView::npos) break;
        pos = sep + 1u;
    }
    return true;
}

[[nodiscard]] Str NormalizeSlashes(StrView path) {
    Str out{path};
    std::ranges::replace(out, '\\', '/');
    while (out.starts_with("./")) out.erase(0u, kMinAssetPrefixLen);
    return out;
}

[[nodiscard]] bool IsValidComponentId(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxComponentIdChars || id.find("..") != StrView::npos) return false;
    return std::ranges::all_of(id, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || IsAsciiDigit(ch) || ch == '-' || ch == '_' || ch == '.';
    });
}

[[nodiscard]] Expected<Str, Str> ReadRequiredTomlString(const core::toml::Table& table, StrView key) {
    const auto val = table.GetString(key);
    if (!val || val->empty()) {
        return std::unexpected(std::format("component field '{}' must be a non-empty string", key));
    }
    return Str{*val};
}

[[nodiscard]] Expected<void, Str> ValidateComponentDestination(const ComponentEntry& entry) {
    if (entry.is_archive && entry.destination.empty()) return {};
    if (!IsSafeRelativePath(entry.destination)) {
        return std::unexpected(std::format("component '{}' has unsafe destination '{}'", entry.id, entry.destination));
    }
    if (entry.kind == ComponentKind::Mod) {
        if (entry.destination.find_first_of("/\\") != Str::npos || !ToLowerAscii(entry.destination).ends_with(".pk4")) {
            return std::unexpected(std::format("mod component '{}' destination must be a .pk4 filename", entry.id));
        }
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseOptionalComponentFields(const core::toml::Table& table, ComponentEntry& entry) {
    if (const auto target = table.GetString("target")) entry.target = ToLowerAscii(TrimAscii(*target));
    if (const core::toml::Value* abi_val = table.find("abi_version"); abi_val != nullptr) {
        const auto abi = abi_val->AsI64();
        if (!abi || *abi <= 0 || !std::in_range<u32>(*abi)) {
            return std::unexpected(std::format("component '{}' has invalid abi_version", entry.id));
        }
        entry.abi_version = static_cast<u32>(*abi);
    }
    if (entry.kind == ComponentKind::GameModule && !entry.abi_version.has_value()) {
        return std::unexpected(std::format("game_module component '{}' must specify abi_version", entry.id));
    }
    if (const core::toml::Value* size_val = table.find("size"); size_val != nullptr) {
        const auto sz = size_val->AsI64();
        if (!sz || *sz < 0) return std::unexpected(std::format("component '{}' has invalid size", entry.id));
        entry.size = static_cast<u64>(*sz);
    }
    if (const auto arch = table.GetBool("archive")) entry.is_archive = *arch;
    if (const auto dest = table.GetString("destination")) {
        entry.destination = NormalizeSlashes(*dest);
    } else if (entry.kind == ComponentKind::Mod) {
        entry.destination = entry.id + ".pk4";
    }
    return ValidateComponentDestination(entry);
}

[[nodiscard]] Expected<ComponentEntry, Str> ParseComponentEntry(const core::toml::Table& table,
                                                                bool allow_custom_source) {
    ComponentEntry entry{};
    auto id = ReadRequiredTomlString(table, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    if (!IsValidComponentId(*id)) return std::unexpected(std::format("invalid component id '{}'", *id));
    entry.id = std::move(*id);

    auto kind_str = ReadRequiredTomlString(table, "kind");
    if (!kind_str) return std::unexpected(std::move(kind_str.error()));
    const auto kind = ParseComponentKind(*kind_str);
    if (!kind) return std::unexpected(std::format("unknown component kind '{}'", *kind_str));
    entry.kind = *kind;

    auto version = ReadRequiredTomlString(table, "version");
    auto url = ReadRequiredTomlString(table, "url");
    auto sha = ReadRequiredTomlString(table, "sha256");
    if (!version) return std::unexpected(std::move(version.error()));
    if (!url) return std::unexpected(std::move(url.error()));
    if (!sha) return std::unexpected(std::move(sha.error()));
    if (!IsAllowedUpdateUrl(*url, allow_custom_source)) {
        return std::unexpected(std::format("component '{}' url is not allowed: '{}'", entry.id, *url));
    }
    if (!IsValidSha256Hex(*sha)) {
        return std::unexpected(std::format("component '{}' has invalid sha256 digest", entry.id));
    }
    entry.version = std::move(*version);
    entry.url = std::move(*url);
    entry.sha256 = ToLowerAscii(*sha);
    if (auto opt_res = ParseOptionalComponentFields(table, entry); !opt_res) {
        return std::unexpected(std::move(opt_res.error()));
    }
    return entry;
}

[[nodiscard]] bool MatchesComponentFilter(const ComponentEntry& entry, StrView lower_target,
                                          Span<const StrView> selected_ids,
                                          Span<const ComponentKind> selected_kinds) noexcept {
    if (!entry.target.empty() && entry.target != "any" && entry.target != lower_target) return false;
    if (!selected_ids.empty() && std::ranges::find(selected_ids, StrView{entry.id}) == selected_ids.end()) {
        return false;
    }
    if (!selected_kinds.empty() && std::ranges::find(selected_kinds, entry.kind) == selected_kinds.end()) {
        return false;
    }
    return true;
}

} // namespace

Opt<SemanticVersion> ParseVersion(StrView text) {
    text = StripLeadingV(TrimAscii(text));
    if (text.empty()) return std::nullopt;

    SemanticVersion out{};
    if (const usize plus = text.find('+'); plus != StrView::npos) {
        const StrView meta = text.substr(plus + 1u);
        if (meta.empty()) return std::nullopt;
        out.build_metadata = Str{meta};
        text = text.substr(0u, plus);
    }
    if (const usize dash = text.find('-'); dash != StrView::npos) {
        const StrView pre = text.substr(dash + 1u);
        if (pre.empty()) return std::nullopt;
        out.prerelease = Str{pre};
        text = text.substr(0u, dash);
    }
    if (text.empty()) return std::nullopt;

    std::array<u32, kMaxVersionParts> parts{};
    usize count = 0u;
    usize pos = 0u;
    while (pos <= text.size()) {
        if (count >= kMaxVersionParts) return std::nullopt;
        const usize dot = text.find('.', pos);
        const StrView seg = dot == StrView::npos ? text.substr(pos) : text.substr(pos, dot - pos);
        if (!ParseU32Strict(seg, parts[count])) return std::nullopt;
        ++count;
        if (dot == StrView::npos) break;
        pos = dot + 1u;
    }
    constexpr usize kTweakPartIndex = 3u;
    out.major = parts[0u];
    out.minor = parts[1u];
    out.patch = parts[2u];
    out.tweak = parts[kTweakPartIndex];
    return out;
}

i32 CompareVersions(const SemanticVersion& lhs, const SemanticVersion& rhs) noexcept {
    const std::array<u32, kMaxVersionParts> lparts{lhs.major, lhs.minor, lhs.patch, lhs.tweak};
    const std::array<u32, kMaxVersionParts> rparts{rhs.major, rhs.minor, rhs.patch, rhs.tweak};
    if (lparts != rparts) return lparts < rparts ? -1 : 1;
    return ComparePrerelease(lhs.prerelease, rhs.prerelease);
}

i32 CompareVersions(StrView lhs, StrView rhs) noexcept {
    const auto left = ParseVersion(lhs);
    const auto right = ParseVersion(rhs);
    if (!left || !right) {
        if (lhs == rhs) return 0;
        return lhs < rhs ? -1 : 1;
    }
    return CompareVersions(*left, *right);
}

Str StripVersionBuildMetadata(StrView version) {
    version = TrimAscii(version);
    if (const usize plus = version.find('+'); plus != StrView::npos) version = version.substr(0u, plus);
    if (const usize gpos = version.find("-g"); gpos != StrView::npos) {
        const StrView tail = version.substr(gpos + kMinAssetPrefixLen);
        if (LooksLikeHexToken(tail, kMinHexTokenLen)) version = version.substr(0u, gpos);
    }
    return Str{version};
}

Str FormatPlayerChangelog(StrView raw_notes, usize max_chars) {
    Str out;
    usize pos = 0u;
    bool in_fence = false;
    while (pos < raw_notes.size()) {
        const StrView line = TrimHorizontalSpace(TakeNextLine(raw_notes, pos));
        if (line.starts_with("```")) {
            in_fence = !in_fence;
            continue;
        }
        if (in_fence || line.empty() || line == "---" || ContainsTechnicalNoise(line)) continue;
        const Str formatted = FormatChangelogLine(line);
        if (!formatted.empty() && !AppendChangelogLine(out, formatted, max_chars)) break;
    }
    return out;
}

bool IsValidUpdateChannel(StrView channel) noexcept {
    const Str lower = ToLowerAscii(TrimAscii(channel));
    return lower == "stable" || lower == "beta" || lower == "dev" || lower == "prerelease";
}

bool IsValidRepositorySlug(StrView repository) noexcept {
    const usize slash = repository.find('/');
    if (slash == StrView::npos || slash == 0u || slash + 1u >= repository.size() ||
        repository.find('/', slash + 1u) != StrView::npos) {
        return false;
    }
    return SafeRepoPart(repository.substr(0u, slash)) && SafeRepoPart(repository.substr(slash + 1u));
}

bool IsAllowedUpdateUrl(StrView url, bool allow_custom_source) noexcept {
    constexpr StrView kHttpsPrefix = "https://";
    if (!url.starts_with(kHttpsPrefix)) return false;
    if (std::ranges::any_of(url, [](c8 ch) noexcept { return static_cast<u8>(ch) <= kMinPrintableAscii; })) {
        return false;
    }
    const StrView after_scheme = url.substr(kHttpsPrefix.size());
    const usize host_end = after_scheme.find_first_of("/?#\\");
    const StrView authority = host_end == StrView::npos ? after_scheme : after_scheme.substr(0u, host_end);
    if (authority.empty() || authority.find('@') != StrView::npos) return false;
    if (allow_custom_source) return true;
    return core::EqualsIgnoreCaseAscii(authority, "api.github.com") ||
           core::EqualsIgnoreCaseAscii(authority, "github.com") ||
           core::EqualsIgnoreCaseAscii(authority, "objects.githubusercontent.com") ||
           core::EqualsIgnoreCaseAscii(authority, "release-assets.githubusercontent.com");
}

bool IsValidSha256Hex(StrView hex) noexcept {
    return hex.size() == kSha256HexLength && std::ranges::all_of(hex, IsAsciiHex);
}

bool ConstantTimeSha256HexEqual(StrView lhs, StrView rhs) noexcept {
    const auto left = ParseSha256Digest(lhs);
    const auto right = ParseSha256Digest(rhs);
    if (!left || !right) return false;
    return ConstantTimeDigestEqual(*left, *right);
}

bool VerifySha256Hex(ByteSpan data, StrView expected_hex) noexcept {
    const auto expected = ParseSha256Digest(expected_hex);
    if (!expected) return false;
    const core::SHA256Digest actual = core::Sha256(data);
    return ConstantTimeDigestEqual(actual, *expected);
}

Expected<Str, Str> CanonicalizeSignedUpdateMetadata(const SignedUpdateMetadata& metadata) {
    const StrView version = TrimAscii(metadata.version);
    const StrView target = TrimAscii(metadata.target_platform);
    const StrView component = TrimAscii(metadata.component);
    const StrView sha = TrimAscii(metadata.sha256_digest);
    if (version.empty() || HasControlChars(version) || !ParseVersion(version)) {
        return std::unexpected(Str{"signed update metadata has invalid version"});
    }
    if (target.empty() || HasControlChars(target)) {
        return std::unexpected(Str{"signed update metadata has invalid target_platform"});
    }
    if (component.empty() || HasControlChars(component)) {
        return std::unexpected(Str{"signed update metadata has invalid component"});
    }
    if (!IsValidSha256Hex(sha)) {
        return std::unexpected(Str{"signed update metadata has invalid sha256_digest"});
    }
    return std::format(
        "engine-update-v1\nversion={}\ntarget_platform={}\ncomponent={}\nabi_version={}\nsha256_digest={}\n", version,
        ToLowerAscii(target), component, metadata.abi_version, ToLowerAscii(sha));
}

Expected<void, Str> VerifySignedUpdateMetadata(const SignedUpdateMetadata& metadata, ByteSpan signature,
                                               const UpdateSignatureVerifyFn& verify_signature) {
    if (!verify_signature) {
        return std::unexpected(Str{"update signature verification disabled: missing trusted verifier"});
    }
    if (signature.empty()) {
        return std::unexpected(Str{"update signature is empty"});
    }
    auto canonical = CanonicalizeSignedUpdateMetadata(metadata);
    if (!canonical) return std::unexpected(std::move(canonical.error()));
    const ByteSpan canonical_bytes = std::as_bytes(std::span{canonical->data(), canonical->size()});
    if (!verify_signature(canonical_bytes, signature)) {
        return std::unexpected(Str{"update cryptographic signature verification failed"});
    }
    return {};
}

Expected<void, Str> ApplyUpdate(const UpdateApplyRequest& request, const UpdateSignatureVerifyFn& verify_signature,
                                const UpdateApplyCommitFn& commit, Opt<u32> expected_abi_version) {
    if (!verify_signature) {
        return std::unexpected(Str{"update apply disabled: missing trusted signature verifier"});
    }
    if (!commit) {
        return std::unexpected(Str{"update apply requires a commit callback"});
    }
    if (!ParseVersion(request.current_version) || !ParseVersion(request.metadata.version)) {
        return std::unexpected(Str{"update apply version is invalid"});
    }
    if (CompareVersions(request.metadata.version, request.current_version) <= 0) {
        return std::unexpected(Str{"update version downgrade or reinstall rejected"});
    }
    if (expected_abi_version.has_value() && request.metadata.abi_version != *expected_abi_version) {
        return std::unexpected(std::format("update abi_version {} does not match expected {}",
                                           request.metadata.abi_version, *expected_abi_version));
    }
    if (auto sig_ok = VerifySignedUpdateMetadata(request.metadata, request.signature, verify_signature); !sig_ok) {
        return sig_ok;
    }
    if (!VerifySha256Hex(request.payload, request.metadata.sha256_digest)) {
        return std::unexpected(Str{"update payload failed SHA-256 verification"});
    }
    return commit(request.metadata, request.payload);
}

Opt<Str> ParseChecksumForAsset(StrView sums_text, StrView asset_name) {
    usize pos = 0u;
    while (pos < sums_text.size()) {
        const StrView line = TrimHorizontalSpace(TakeNextLine(sums_text, pos));
        if (line.empty() || line.starts_with('#')) continue;
        const usize sep = line.find_first_of(" \t");
        if (sep == StrView::npos) continue;
        const StrView hash = line.substr(0u, sep);
        const usize name_pos = line.find_first_not_of(" \t", sep);
        if (name_pos == StrView::npos) continue;
        StrView file = line.substr(name_pos);
        if (file.starts_with('*')) file.remove_prefix(1u);
        if (file == asset_name && IsValidSha256Hex(hash)) return ToLowerAscii(hash);
    }
    return std::nullopt;
}

Expected<UpdateFetchResponse, Str> FetchBounded(StrView url, usize max_bytes, bool allow_custom_source,
                                                const UpdateStreamFetchFn& stream_fetch) {
    if (!stream_fetch) return std::unexpected(Str{"update fetch requires a streaming callback"});
    if (!IsAllowedUpdateUrl(url, allow_custom_source)) {
        return std::unexpected(std::format("update fetch URL is not allowed: '{}'", url));
    }
    Str streamed_body;
    usize received = 0u;
    bool oversized = false;
    const UpdateChunkFn on_chunk = [&](ByteSpan chunk) -> bool {
        if (chunk.size() > max_bytes || received > max_bytes - chunk.size()) {
            oversized = true;
            return false;
        }
        received += chunk.size();
        streamed_body.append(reinterpret_cast<const c8*>(chunk.data()), chunk.size());
        return true;
    };
    UpdateFetchResponse resp = stream_fetch(url, max_bytes, on_chunk);
    if (oversized) {
        return std::unexpected(std::format("update response exceeded max_bytes limit ({})", max_bytes));
    }
    if (!streamed_body.empty() && resp.body.empty()) resp.body = std::move(streamed_body);
    if (auto valid = ValidateFetchResponse(resp, max_bytes, allow_custom_source); !valid) {
        return std::unexpected(std::move(valid.error()));
    }
    return resp;
}

Expected<ReleaseInfo, Str> ParseGitHubReleaseJson(StrView json, StrView target_substr, StrView channel,
                                                  bool allow_custom_source) {
    const Str norm_channel = channel.empty() ? Str{kDefaultUpdateChannel} : ToLowerAscii(TrimAscii(channel));
    auto parsed = core::json::ParseText(json);
    if (!parsed) return std::unexpected(std::format("release JSON parse failed: {}", parsed.error()));

    const core::json::Value* release = SelectReleaseObject(*parsed, norm_channel);
    if (release == nullptr) return std::unexpected(Str{"no matching non-draft release found in JSON"});

    const auto tag = JsonString(*release, "tag_name");
    if (!tag || !ValidReleaseTag(*tag)) return std::unexpected(Str{"release JSON missing valid tag_name"});

    ReleaseInfo out{};
    out.tag = Str{*tag};
    out.version = Str{StripLeadingV(out.tag)};
    out.draft = JsonBool(*release, "draft");
    out.prerelease = JsonBool(*release, "prerelease");
    if (const auto title = JsonString(*release, "name")) out.title = Str{*title};
    if (const auto body = JsonString(*release, "body")) out.notes = Str{*body};
    PopulateAssetsFromJson(*release, target_substr, out);
    if (auto url_ok = ValidateReleaseUrls(out, allow_custom_source); !url_ok) {
        return std::unexpected(std::move(url_ok.error()));
    }
    return out;
}

Expected<ReleaseInfo, Str> ParseReleasesAtomXml(StrView xml, StrView tag_prefix, StrView channel) {
    const Str norm_channel = channel.empty() ? Str{kDefaultUpdateChannel} : ToLowerAscii(TrimAscii(channel));
    Opt<ReleaseInfo> fallback;
    usize pos = 0u;
    for (usize count = 0u; count < kMaxAtomEntries; ++count) {
        const auto entry = NextAtomEntryBlock(xml, pos);
        if (!entry) break;
        auto parsed = ParseAtomEntry(*entry, tag_prefix, norm_channel);
        if (!parsed) continue;
        if (!fallback.has_value()) fallback = *parsed;
        if (norm_channel != "beta" || parsed->prerelease) return std::move(*parsed);
    }
    if (fallback.has_value()) return std::move(*fallback);
    return std::unexpected(Str{"no matching release entry found in Atom XML"});
}

UpdateCheckResult CheckForUpdate(const UpdateSourceConfig& config, StrView current_version,
                                 const UpdateFetchFn& fetch) {
    if (!fetch) {
        UpdateCheckResult out{};
        out.current_version = Str{TrimAscii(current_version)};
        out.error = "update check requires a fetch callback";
        return out;
    }
    const InternalFetchFn bounded = [&config, &fetch](StrView url,
                                                      usize max_bytes) -> Expected<UpdateFetchResponse, Str> {
        UpdateFetchResponse resp = fetch(url, max_bytes);
        if (auto valid = ValidateFetchResponse(resp, max_bytes, config.allow_custom_source); !valid) {
            return std::unexpected(std::move(valid.error()));
        }
        return resp;
    };
    return RunUpdateCheck(config, current_version, bounded);
}

UpdateCheckResult CheckForUpdateStreaming(const UpdateSourceConfig& config, StrView current_version,
                                          const UpdateStreamFetchFn& stream_fetch) {
    if (!stream_fetch) {
        UpdateCheckResult out{};
        out.current_version = Str{TrimAscii(current_version)};
        out.error = "update check requires a streaming fetch callback";
        return out;
    }
    const InternalFetchFn bounded = [&config, &stream_fetch](StrView url,
                                                             usize max_bytes) -> Expected<UpdateFetchResponse, Str> {
        return FetchBounded(url, max_bytes, config.allow_custom_source, stream_fetch);
    };
    return RunUpdateCheck(config, current_version, bounded);
}

Opt<ComponentKind> ParseComponentKind(StrView text) noexcept {
    const Str lower = ToLowerAscii(TrimAscii(text));
    if (lower == "engine") return ComponentKind::Engine;
    if (lower == "game_module" || lower == "game-module" || lower == "module") return ComponentKind::GameModule;
    if (lower == "assets" || lower == "asset") return ComponentKind::Assets;
    if (lower == "mod" || lower == "pack") return ComponentKind::Mod;
    return std::nullopt;
}

Expected<ComponentManifest, Str> ParseComponentManifestToml(StrView toml_text, bool allow_custom_source) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(std::format("component manifest TOML error: {}", parsed.error()));

    ComponentManifest out{};
    if (const auto schema = parsed->GetI64("schema")) {
        if (*schema != static_cast<i64>(kComponentSchemaVersion)) {
            return std::unexpected(std::format("unsupported component manifest schema {}", *schema));
        }
        out.schema = static_cast<i32>(*schema);
    }
    if (const auto channel = parsed->GetString("channel")) out.channel = ToLowerAscii(TrimAscii(*channel));

    const core::toml::Array* components = parsed->GetArray("components");
    if (components == nullptr) return out;

    out.components.reserve(components->size());
    for (const core::toml::Value& item : *components) {
        const core::toml::Table* tbl = item.AsTable();
        if (tbl == nullptr) return std::unexpected(Str{"component entry must be a TOML table"});
        auto entry = ParseComponentEntry(*tbl, allow_custom_source);
        if (!entry) return std::unexpected(std::move(entry.error()));
        out.components.push_back(std::move(*entry));
    }
    return out;
}

ComponentUpdatePlan PlanComponentUpdates(const ComponentManifest& manifest, Span<const InstalledComponent> installed,
                                         StrView target_triple, Span<const StrView> selected_ids,
                                         Span<const ComponentKind> selected_kinds, Opt<u32> expected_abi_version,
                                         bool allow_custom_source) {
    ComponentUpdatePlan plan{.ok = true, .error = {}, .items = {}};
    const Str lower_target = ToLowerAscii(TrimAscii(target_triple));

    for (const ComponentEntry& entry : manifest.components) {
        if (!MatchesComponentFilter(entry, lower_target, selected_ids, selected_kinds)) continue;
        if (!IsAllowedUpdateUrl(entry.url, allow_custom_source)) {
            return {.ok = false,
                    .error = std::format("component '{}' url is not allowed: '{}'", entry.id, entry.url),
                    .items = {}};
        }
        if (entry.kind == ComponentKind::GameModule) {
            if (!entry.abi_version.has_value()) {
                return {.ok = false,
                        .error = std::format("game_module '{}' is missing required abi_version", entry.id),
                        .items = {}};
            }
            if (expected_abi_version.has_value() && *entry.abi_version != *expected_abi_version) {
                return {.ok = false,
                        .error = std::format("game_module '{}' abi_version {} is incompatible with expected {}",
                                             entry.id, *entry.abi_version, *expected_abi_version),
                        .items = {}};
            }
        }
        const auto existing = std::ranges::find(installed, entry.id, &InstalledComponent::id);
        if (existing == installed.end()) {
            plan.items.push_back({.entry = entry, .action = ComponentPlanAction::Install, .installed_version = {}});
            continue;
        }
        const i32 cmp = CompareVersions(entry.version, existing->version);
        if (cmp < 0) continue;
        if (cmp == 0 && ConstantTimeSha256HexEqual(existing->sha256, entry.sha256)) continue;
        const ComponentPlanAction action = cmp > 0 ? ComponentPlanAction::Upgrade : ComponentPlanAction::Repair;
        plan.items.push_back({.entry = entry, .action = action, .installed_version = existing->version});
    }
    return plan;
}

} // namespace client::updater
