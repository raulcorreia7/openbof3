#include <engine/core/json/json.hpp>
#include <engine/core/strings.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <utility>

namespace client::updater {
namespace {

using core::c8;
using core::Expected;
using core::i32;
using core::IsAsciiDigit;
using core::IsAsciiHex;
using core::Opt;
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
constexpr u8 kUtf8ContMask = 0xC0u;
constexpr u8 kUtf8ContTag = 0x80u;
constexpr usize kXmlEntryPrefixLen = 6u;
constexpr usize kXmlEntryCloseLen = 8u;
constexpr usize kMinAssetPrefixLen = 2u;

[[nodiscard]] StrView StripLeadingV(StrView text) noexcept {
    if (text.starts_with('v') || text.starts_with('V')) text.remove_prefix(1u);
    return text;
}

template <std::unsigned_integral T> [[nodiscard]] bool ParseUnsignedStrict(StrView text, T& out) noexcept {
    if (text.empty() || !std::ranges::all_of(text, IsAsciiDigit)) return false;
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
    const bool lhs_num = ParseUnsignedStrict(lhs, lnum);
    const bool rhs_num = ParseUnsignedStrict(rhs, rnum);
    if (lhs_num && rhs_num) {
        if (lnum == rnum) return 0;
        return lnum < rnum ? -1 : 1;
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
        if (const i32 cmp = ComparePrereleaseSegment(NextDotSegment(lhs), NextDotSegment(rhs)); cmp != 0) return cmp;
    }
    if (lhs.empty() && rhs.empty()) return 0;
    return lhs.empty() ? -1 : 1;
}

[[nodiscard]] bool LooksLikeHexToken(StrView token, usize min_len) noexcept {
    return token.size() >= min_len && std::ranges::all_of(token, IsAsciiHex);
}

[[nodiscard]] StrView TrimTokenAffixes(StrView tok) noexcept {
    while (!tok.empty() && (tok.front() == '`' || tok.front() == '(' || tok.front() == '[')) tok.remove_prefix(1u);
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
    while (!tok.empty() && (tok.back() == ',' || tok.back() == '.' || tok.back() == ';')) tok.remove_suffix(1u);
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
    line = internal::TrimHorizontalSpace(line);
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
    struct Entity {
        StrView seq;
        c8 ch;
    };
    constexpr std::array<Entity, 6u> kEntities = {{
        {"&amp;", '&'},
        {"&lt;", '<'},
        {"&gt;", '>'},
        {"&quot;", '"'},
        {"&#39;", '\''},
        {"&apos;", '\''},
    }};
    Str out;
    out.reserve(text.size());
    for (usize i = 0u; i < text.size(); ++i) {
        if (text[i] == '&') {
            const StrView tail = text.substr(i);
            bool matched = false;
            for (const Entity& ent : kEntities) {
                if (tail.starts_with(ent.seq)) {
                    out.push_back(ent.ch);
                    i += ent.seq.size() - 1u;
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
        }
        out.push_back(text[i]);
    }
    return out;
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

[[nodiscard]] Opt<ReleaseInfo> ParseAtomEntry(StrView entry, StrView tag_prefix, StrView channel) {
    const auto tag = ExtractAtomEntryTag(entry);
    if (!tag || (!tag_prefix.empty() && !tag->starts_with(tag_prefix))) return std::nullopt;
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

    if (const auto semver = core::ParseSemVer(text); semver.has_value()) {
        out.major = semver->major;
        out.minor = semver->minor;
        out.patch = semver->patch;
        return out;
    }

    std::array<u32, kMaxVersionParts> parts{};
    usize count = 0u;
    usize pos = 0u;
    while (pos <= text.size()) {
        if (count >= kMaxVersionParts) return std::nullopt;
        const usize dot = text.find('.', pos);
        const StrView seg = dot == StrView::npos ? text.substr(pos) : text.substr(pos, dot - pos);
        if (!ParseUnsignedStrict(seg, parts[count++])) return std::nullopt;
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
        if (LooksLikeHexToken(version.substr(gpos + kMinAssetPrefixLen), kMinHexTokenLen)) {
            version = version.substr(0u, gpos);
        }
    }
    return Str{version};
}

Str FormatPlayerChangelog(StrView raw_notes, usize max_chars) {
    Str out;
    usize pos = 0u;
    bool in_fence = false;
    while (pos < raw_notes.size()) {
        const StrView line = internal::TrimHorizontalSpace(internal::TakeNextLine(raw_notes, pos));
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

Opt<Str> ParseChecksumForAsset(StrView sums_text, StrView asset_name) {
    usize pos = 0u;
    while (pos < sums_text.size()) {
        const StrView line = internal::TrimHorizontalSpace(internal::TakeNextLine(sums_text, pos));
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
    if (auto url_ok = internal::ValidateReleaseUrls(out, allow_custom_source); !url_ok) {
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

} // namespace client::updater
