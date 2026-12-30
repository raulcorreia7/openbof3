#include <engine/core/i18n/locale_id.hpp>

#include <algorithm>
#include <utility>

namespace core::i18n {

namespace {

[[nodiscard]] bool IsAllAlpha(StrView text) noexcept {
    return !text.empty() && std::ranges::all_of(text, [](c8 ch) noexcept { return core::IsAsciiAlpha(ch); });
}

[[nodiscard]] bool IsAllDigits(StrView text) noexcept {
    return !text.empty() && std::ranges::all_of(text, [](c8 ch) noexcept { return core::IsAsciiDigit(ch); });
}

[[nodiscard]] Str TitleAscii(StrView text) {
    Str out = core::ToLowerAscii(text);
    if (!out.empty()) {
        out.front() = core::ToUpperAscii(out.front());
    }
    return out;
}

void PushUnique(std::vector<LocaleId>& chain, LocaleId item) {
    if (item.Empty()) return;
    if (std::ranges::find(chain, item) == chain.end()) {
        chain.push_back(std::move(item));
    }
}

} // namespace

Str LocaleId::Canonical() const {
    Str out = language;
    if (!script.empty()) {
        out.push_back('-');
        out.append(script);
    }
    if (!region.empty()) {
        out.push_back('-');
        out.append(region);
    }
    return out;
}

Str LocaleId::LowerTag() const {
    return core::ToLowerAscii(Canonical());
}

Opt<LocaleId> LocaleId::Parse(StrView tag) {
    const StrView trimmed = core::TrimAscii(tag);
    if (trimmed.empty()) return std::nullopt;

    std::vector<StrView> parts;
    usize start = 0u;
    while (start <= trimmed.size()) {
        const usize sep = trimmed.find_first_of("-_", start);
        const StrView part = sep == StrView::npos ? trimmed.substr(start) : trimmed.substr(start, sep - start);
        if (part.empty()) return std::nullopt;
        parts.push_back(part);
        if (sep == StrView::npos) break;
        start = sep + 1u;
    }

    if (parts.empty() || parts.size() > 3u) return std::nullopt;

    const StrView lang = parts[0];
    if ((lang.size() != 2u && lang.size() != 3u) || !IsAllAlpha(lang)) {
        return std::nullopt;
    }

    LocaleId result{};
    result.language = core::ToLowerAscii(lang);

    usize idx = 1u;
    if (idx < parts.size() && parts[idx].size() == 4u && IsAllAlpha(parts[idx])) {
        result.script = TitleAscii(parts[idx]);
        ++idx;
    }

    if (idx < parts.size()) {
        const StrView reg = parts[idx];
        const bool is_alpha_region = reg.size() == 2u && IsAllAlpha(reg);
        const bool is_numeric_region = reg.size() == 3u && IsAllDigits(reg);
        if (!is_alpha_region && !is_numeric_region) return std::nullopt;
        result.region = core::ToUpperAscii(reg);
        ++idx;
    }

    if (idx != parts.size()) return std::nullopt;
    return result;
}

std::vector<LocaleId> LocaleId::ParentChain() const {
    std::vector<LocaleId> chain;
    if (Empty()) return chain;

    PushUnique(chain, *this);

    if (language == "zh" && (region == "HK" || region == "MO")) {
        PushUnique(chain, LocaleId{.language = language, .script = script, .region = "TW"});
        if (!script.empty()) {
            PushUnique(chain, LocaleId{.language = language, .script = {}, .region = "TW"});
        }
    }

    if (!script.empty() && !region.empty()) {
        PushUnique(chain, LocaleId{.language = language, .script = script, .region = {}});
    }

    if (!script.empty() || !region.empty()) {
        PushUnique(chain, LocaleId{.language = language, .script = {}, .region = {}});
    }

    return chain;
}

std::vector<LocaleId> LocaleId::FallbackChain() const {
    return FallbackChain(LocaleId{.language = "en", .script = {}, .region = {}});
}

std::vector<LocaleId> LocaleId::FallbackChain(const LocaleId& default_fallback) const {
    std::vector<LocaleId> chain = ParentChain();
    for (LocaleId& fb : default_fallback.ParentChain()) {
        PushUnique(chain, std::move(fb));
    }
    return chain;
}

bool LocaleId::Matches(const LocaleId& candidate) const noexcept {
    if (Empty() || candidate.Empty()) return false;
    if (*this == candidate) return true;
    if (language != candidate.language) return false;
    if (language == "zh" && (region == "HK" || region == "MO") && candidate.region == "TW" &&
        (candidate.script.empty() || candidate.script == script)) {
        return true;
    }
    if (!candidate.script.empty() && candidate.script != script) return false;
    return candidate.region.empty() || candidate.region == region;
}

Opt<usize> LocaleId::BestMatchIndex(Span<const LocaleId> available) const {
    if (Empty() || available.empty()) return std::nullopt;
    const std::vector<LocaleId> chain = ParentChain();
    for (const LocaleId& target : chain) {
        for (usize i = 0u; i < available.size(); ++i) {
            if (available[i] == target) return i;
        }
    }
    for (usize i = 0u; i < available.size(); ++i) {
        if (available[i].language == language &&
            (script.empty() || available[i].script.empty() || available[i].script == script)) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace core::i18n
