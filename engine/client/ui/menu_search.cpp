#include <engine/client/ui/menu_registry.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <utility>

namespace client::ui {

namespace {

inline constexpr core::usize kHaystackSeparators = 5u;

[[nodiscard]] core::Str LocalizeText(const MenuContext& context, core::StrView key, core::StrView fallback) {
    return (context.localize && !key.empty()) ? context.localize(key, fallback) : core::Str(fallback);
}

struct SearchEntry {
    core::Str page_id{};
    core::Str tab_id{};
    core::Str row_id{};
    core::Str title{};
    core::Str help{};
    core::Str id{};
    core::Str path{};
    core::Str synonyms{};
    core::Str terms{};
    core::i32 base_score = 0;
};

[[nodiscard]] core::StrView SliceField(const core::Str& buf, core::u32 off, core::u32 len) noexcept {
    return core::StrView(buf).substr(off, len);
}

void AppendLowerField(core::Str& dst, core::StrView src, core::u32& off, core::u32& len, bool leading_space) {
    if (leading_space) dst.push_back(' ');
    off = static_cast<core::u32>(dst.size());
    for (const core::c8 ch : src) dst.push_back(core::ToLowerAscii(ch));
    len = static_cast<core::u32>(dst.size()) - off;
}

template <typename CachedEntry> [[nodiscard]] CachedEntry MakeCachedSearchEntry(SearchEntry&& entry) {
    CachedEntry out{};
    out.lower_buf.reserve(entry.title.size() + entry.help.size() + entry.id.size() + entry.path.size() +
                          entry.synonyms.size() + entry.terms.size() + kHaystackSeparators);
    core::u32 title_off = 0u;
    AppendLowerField(out.lower_buf, entry.title, title_off, out.title_len, false);
    AppendLowerField(out.lower_buf, entry.help, out.help_off, out.help_len, true);
    AppendLowerField(out.lower_buf, entry.id, out.id_off, out.id_len, true);
    AppendLowerField(out.lower_buf, entry.path, out.path_off, out.path_len, true);
    AppendLowerField(out.lower_buf, entry.synonyms, out.synonyms_off, out.synonyms_len, true);
    AppendLowerField(out.lower_buf, entry.terms, out.terms_off, out.terms_len, true);
    out.hit = SearchHit{
        .page_id = std::move(entry.page_id),
        .tab_id = std::move(entry.tab_id),
        .row_id = std::move(entry.row_id),
        .title = std::move(entry.title),
        .path = std::move(entry.path),
        .help = std::move(entry.help),
        .score = entry.base_score,
    };
    out.base_score = entry.base_score;
    return out;
}

[[nodiscard]] std::vector<core::StrView> QueryTokenViews(core::StrView query_lower) {
    std::vector<core::StrView> tokens;
    core::usize pos = 0u;
    while (pos < query_lower.size()) {
        while (pos < query_lower.size() && core::IsAsciiSpace(query_lower[pos])) ++pos;
        const core::usize start = pos;
        while (pos < query_lower.size() && !core::IsAsciiSpace(query_lower[pos])) ++pos;
        if (pos > start) tokens.push_back(query_lower.substr(start, pos - start));
    }
    return tokens;
}

template <typename CachedEntry>
[[nodiscard]] core::i32 TokenScore(const CachedEntry& entry, core::StrView token) noexcept {
    if (SliceField(entry.lower_buf, 0u, entry.title_len).find(token) != core::StrView::npos) return kScoreTitleToken;
    if (SliceField(entry.lower_buf, entry.synonyms_off, entry.synonyms_len).find(token) != core::StrView::npos) {
        return kScoreSynonymToken;
    }
    if (SliceField(entry.lower_buf, entry.id_off, entry.id_len).find(token) != core::StrView::npos) {
        return kScoreIdToken;
    }
    if (SliceField(entry.lower_buf, entry.help_off, entry.help_len).find(token) != core::StrView::npos ||
        SliceField(entry.lower_buf, entry.terms_off, entry.terms_len).find(token) != core::StrView::npos) {
        return kScoreHelpToken;
    }
    return SliceField(entry.lower_buf, entry.path_off, entry.path_len).find(token) != core::StrView::npos
               ? kScorePathToken
               : 0;
}

template <typename CachedEntry>
[[nodiscard]] core::Opt<core::i32> ScoreCachedEntry(const CachedEntry& entry, core::StrView query_lower,
                                                    const std::vector<core::StrView>& tokens) noexcept {
    core::i32 score = entry.base_score;
    for (const core::StrView token : tokens) {
        if (token.empty() || entry.lower_buf.find(token) == core::Str::npos) return std::nullopt;
        score += TokenScore(entry, token);
    }
    if (!query_lower.empty()) {
        const core::StrView title = SliceField(entry.lower_buf, 0u, entry.title_len);
        if (title == query_lower) {
            score += kScoreExactTitle;
        } else if (title.starts_with(query_lower)) {
            score += kScoreTitlePrefix;
        }
    }
    return score;
}

[[nodiscard]] std::vector<SearchEntry> BuildSearchEntries(const PageRegistry& registry, const MenuContext& context) {
    std::vector<SearchEntry> entries;
    for (const PageSpec* page : registry.Pages(context)) {
        if (page->layout == PageLayoutKind::Search) continue;
        const core::Str path = registry.Breadcrumb(page->id, context, true);
        entries.push_back(SearchEntry{
            .page_id = page->id,
            .tab_id = page->tab_id,
            .row_id = {},
            .title = PageRegistry::LocalizedTitle(*page, context),
            .help = PageRegistry::LocalizedHelp(*page, context),
            .id = page->id,
            .path = path,
            .synonyms = page->synonyms,
            .terms = page->keywords,
            .base_score = kScorePageBase,
        });

        if (context.collect_search_items) {
            std::vector<SearchableItem> items;
            context.collect_search_items(page->id, items);
            for (SearchableItem& item : items) {
                if (item.title.empty() && item.help.empty() && item.synonyms.empty() && item.terms.empty()) continue;
                core::Str row_id = item.row_id.empty() ? item.id : std::move(item.row_id);
                entries.push_back(SearchEntry{
                    .page_id = page->id,
                    .tab_id = page->tab_id,
                    .row_id = std::move(row_id),
                    .title = std::move(item.title),
                    .help = std::move(item.help),
                    .id = std::move(item.id),
                    .path = path,
                    .synonyms = std::move(item.synonyms),
                    .terms = std::move(item.terms),
                    .base_score = item.base_score,
                });
            }
        }

        for (const MenuContribution* c : registry.ContributionsFor(page->id, context)) {
            core::Str title = LocalizeText(context, c->title_key, c->title);
            core::Str help = LocalizeText(context, c->help_key, c->help);
            if (title.empty() && help.empty() && c->synonyms.empty() && c->terms.empty()) continue;
            entries.push_back(SearchEntry{
                .page_id = page->id,
                .tab_id = page->tab_id,
                .row_id = c->id,
                .title = std::move(title),
                .help = std::move(help),
                .id = c->id,
                .path = path,
                .synonyms = c->synonyms,
                .terms = c->terms,
                .base_score = kScoreContributionBase,
            });
        }
    }
    return entries;
}

} // namespace

void PageRegistry::RebuildSearchCache(const MenuContext& context, const SearchCacheKey& key) const {
    std::vector<SearchEntry> raw = BuildSearchEntries(*this, context);
    m_search_cache.entries.clear();
    m_search_cache.entries.reserve(raw.size());
    for (SearchEntry& entry : raw) {
        m_search_cache.entries.push_back(MakeCachedSearchEntry<CachedSearchEntry>(std::move(entry)));
    }
    m_search_cache.key = key;
    m_search_cache.valid = true;
    m_search_cache.has_last_query = false;
    ++m_search_cache.rebuilds;
}

std::vector<SearchHit> PageRegistry::Search(core::StrView query, const MenuContext& context) const {
    const SearchCacheKey want{
        .registry_version = m_version,
        .state_revision = context.state_revision,
        .locale_revision = context.locale_revision,
        .modified_only = context.modified_only,
    };
    if (!m_search_cache.valid || m_search_cache.key != want) RebuildSearchCache(context, want);
    if (m_search_cache.has_last_query && m_search_cache.last_query == query) return m_search_cache.last_hits;

    const core::Str query_lower = core::ToLowerAscii(query);
    const core::StrView trimmed_query = core::TrimAscii(query_lower);
    const std::vector<core::StrView> tokens = QueryTokenViews(trimmed_query);
    std::vector<std::pair<core::usize, core::i32>> scored;
    scored.reserve(m_search_cache.entries.size());
    for (core::usize i = 0u; i < m_search_cache.entries.size(); ++i) {
        if (const core::Opt<core::i32> score = ScoreCachedEntry(m_search_cache.entries[i], trimmed_query, tokens)) {
            scored.emplace_back(i, *score);
        }
    }
    std::ranges::stable_sort(scored, [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<SearchHit> hits;
    hits.reserve(scored.size());
    for (const auto& [idx, score] : scored) {
        SearchHit hit = m_search_cache.entries[idx].hit;
        hit.score = score;
        hits.push_back(std::move(hit));
    }
    m_search_cache.last_query.assign(query);
    m_search_cache.last_hits = hits;
    m_search_cache.has_last_query = true;
    return hits;
}

} // namespace client::ui
