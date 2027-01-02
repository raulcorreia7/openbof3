#include <bof3/data/disc_content_compiler.hpp>
#include <bof3/sim/world/dialogue_stepper.hpp>
#include <engine/core/utf8.hpp>

#include <algorithm>
#include <cctype>
#include <format>

namespace bof3::sim_world {
namespace {

[[nodiscard]] Str SanitizeKeySegment(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const auto uc = static_cast<u8>(ch);
        if (std::isalnum(uc) != 0) {
            out.push_back(static_cast<char>(std::tolower(uc)));
        } else if (ch == '_' || ch == '-' || ch == '/' || ch == '.' || ch == ' ') {
            if (!out.empty() && out.back() != '_') out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty()) return "area";
    return out;
}

[[nodiscard]] std::vector<Str> SplitPages(StrView text) {
    constexpr StrView kPageToken = "{PAGE}";
    std::vector<Str> pages;
    usize start = 0u;
    while (start <= text.size()) {
        const usize ff = text.find('\f', start);
        const usize tok = text.find(kPageToken, start);
        if (ff == StrView::npos && tok == StrView::npos) {
            pages.emplace_back(text.substr(start));
            break;
        }
        if (ff != StrView::npos && (tok == StrView::npos || ff < tok)) {
            pages.emplace_back(text.substr(start, ff - start));
            start = ff + 1u;
        } else {
            pages.emplace_back(text.substr(start, tok - start));
            start = tok + kPageToken.size();
        }
    }
    if (pages.empty()) pages.emplace_back();
    return pages;
}

// Extracts prefix containing up to max_clusters visible clusters while preserving
// atomic {CONTROL} tokens and full UTF-8 codepoint sequences.
[[nodiscard]] Str SliceVisibleClusters(StrView page, usize max_clusters) {
    if (max_clusters == 0u || page.empty()) return {};
    usize pos = 0u;
    usize seen = 0u;
    while (pos < page.size()) {
        if (page[pos] == '{') {
            const usize close = page.find('}', pos + 1u);
            if (close != StrView::npos) {
                pos = close + 1u;
                continue;
            }
        }
        if (seen >= max_clusters) break;
        (void)::core::DecodeUtf8Next(page, pos);
        ++seen;
    }
    return Str{page.substr(0u, pos)};
}

} // namespace

DialogueStepper::DialogueStepper(DialogueStepperConfig config) noexcept
    : m_config(config), m_metrics(config.viewport_width) {
    if (m_config.clusters_per_tick == 0u) m_config.clusters_per_tick = 1u;
}

void DialogueStepper::SetViewportWidth(i32 width) noexcept {
    m_config.viewport_width = width;
    m_metrics.SetViewportWidth(width);
}

Str DialogueStepper::MakeCanonicalKey(StrView area_path, u32 message_slot) {
    return std::format("game.text.dialogue.{}.{}", SanitizeKeySegment(area_path), message_slot);
}

Str DialogueStepper::ResolveString(StrView key, StrView retail_fallback, Span<const ::core::i18n::FormatArg> args,
                                   bool& out_translated) const {
    out_translated = false;
    // Strict --vanilla bypass: never consult LocalizationCatalog; preserve retail text verbatim.
    if (m_config.vanilla_bypass || m_catalog == nullptr || key.empty()) {
        return Str{retail_fallback};
    }

    const auto snap = m_catalog->Snapshot();
    if (snap == nullptr) return Str{retail_fallback};
    const StrView hit = snap->Text(key, {});
    if (hit.empty()) return Str{retail_fallback};

    out_translated = true;
    if (!args.empty()) {
        const auto formatted = ::core::i18n::FormatMessage(hit, snap->active_locale, args);
        if (formatted.ok) return formatted.text;
    }
    return Str{hit};
}

bool DialogueStepper::Start(const data::DialoguePrototype& proto, Span<const ::core::i18n::FormatArg> args,
                            StrView override_i18n_key) {
    const Str canonical =
        override_i18n_key.empty() ? MakeCanonicalKey(proto.area_path, proto.message_slot) : Str{override_i18n_key};
    if (!StartRaw(proto.id, canonical, proto.text, proto.choices, args)) return false;
    if (m_state.translated || !override_i18n_key.empty() || m_config.vanilla_bypass || !m_catalog ||
        !proto.choices.empty() || proto.area_path.empty())
        return true;
    const auto snapshot = m_catalog->Snapshot();
    if (!snapshot || !snapshot->HasTranslations()) return true;
    const auto alias = data::catalog_text::ImportedDialogueKey(proto.area_path, proto.message_slot);
    auto display = data::catalog_text::DialogueDisplayText(snapshot->Text(alias));
    if (display.empty()) return true;
    auto pages = SplitPages(display);
    if (pages.size() != m_state.pages.size()) return true;
    m_state.resolved_text = std::move(display);
    m_state.pages = std::move(pages);
    m_state.translated = true;
    PreparePage(0u);
    return true;
}

bool DialogueStepper::StartRaw(StrView dialogue_id, StrView i18n_key, StrView retail_text,
                               Span<const Str> retail_choices, Span<const ::core::i18n::FormatArg> args) {
    Reset();
    m_state.dialogue_id = Str{dialogue_id};
    m_state.i18n_key = Str{i18n_key};
    if (!m_config.vanilla_bypass && m_catalog != nullptr) {
        m_state.catalog_revision = m_catalog->ContentRevision();
    }

    bool text_translated = false;
    m_state.resolved_text = ResolveString(i18n_key, retail_text, args, text_translated);
    m_state.translated = text_translated;
    m_state.pages = SplitPages(m_state.resolved_text);

    m_state.choices.reserve(retail_choices.size());
    for (usize i = 0u; i < retail_choices.size(); ++i) {
        bool choice_translated = false;
        const Str choice_key = i18n_key.empty() ? Str{} : std::format("{}.choice_{}", i18n_key, i);
        m_state.choices.push_back(ResolveString(choice_key, retail_choices[i], args, choice_translated));
        m_state.translated = m_state.translated || choice_translated;
    }

    PreparePage(0u);
    return true;
}

void DialogueStepper::PreparePage(usize page_index) {
    m_state.current_page = page_index;
    m_state.revealed_clusters = 0u;
    const StrView page = CurrentPageFullText();
    m_state.total_page_clusters = ::core::i18n::CountTextClusters(page);
    if (m_state.total_page_clusters == 0u) {
        const bool is_last = (m_state.current_page + 1u >= m_state.pages.size());
        if (is_last && !m_state.choices.empty()) {
            m_state.mode = DialogueStepMode::WaitingChoice;
            m_state.selected_choice = 0;
        } else {
            m_state.mode = DialogueStepMode::WaitingPage;
        }
    } else {
        m_state.mode = DialogueStepMode::Revealing;
    }
}

void DialogueStepper::Tick(u32 ticks) {
    if (m_state.mode != DialogueStepMode::Revealing || ticks == 0u) return;
    const usize delta = static_cast<usize>(ticks) * static_cast<usize>(m_config.clusters_per_tick);
    m_state.revealed_clusters = std::min(m_state.total_page_clusters, m_state.revealed_clusters + delta);
    if (m_state.revealed_clusters >= m_state.total_page_clusters) {
        const bool is_last = (m_state.current_page + 1u >= m_state.pages.size());
        if (is_last && !m_state.choices.empty()) {
            m_state.mode = DialogueStepMode::WaitingChoice;
            m_state.selected_choice = std::max(m_state.selected_choice, 0);
        } else {
            m_state.mode = DialogueStepMode::WaitingPage;
        }
    }
}

void DialogueStepper::Confirm() {
    switch (m_state.mode) {
    case DialogueStepMode::Revealing: {
        m_state.revealed_clusters = m_state.total_page_clusters;
        const bool is_last = (m_state.current_page + 1u >= m_state.pages.size());
        if (is_last && !m_state.choices.empty()) {
            m_state.mode = DialogueStepMode::WaitingChoice;
            m_state.selected_choice = std::max(m_state.selected_choice, 0);
        } else {
            m_state.mode = DialogueStepMode::WaitingPage;
        }
        return;
    }
    case DialogueStepMode::WaitingPage:
        if (m_state.current_page + 1u < m_state.pages.size()) {
            PreparePage(m_state.current_page + 1u);
        } else {
            m_state.mode = DialogueStepMode::Finished;
        }
        return;
    case DialogueStepMode::WaitingChoice:
        if (m_state.selected_choice < 0 && !m_state.choices.empty()) m_state.selected_choice = 0;
        m_state.mode = DialogueStepMode::Finished;
        return;
    case DialogueStepMode::Idle:
    case DialogueStepMode::Finished:
        return;
    }
}

bool DialogueStepper::SelectChoice(usize index) noexcept {
    if (m_state.mode != DialogueStepMode::WaitingChoice || index >= m_state.choices.size()) return false;
    m_state.selected_choice = static_cast<i32>(index);
    return true;
}

void DialogueStepper::Reset() noexcept {
    m_state = DialogueStepState{};
}

Str DialogueStepper::VisiblePageText() const {
    return SliceVisibleClusters(CurrentPageFullText(), m_state.revealed_clusters);
}

StrView DialogueStepper::CurrentPageFullText() const noexcept {
    if (m_state.current_page >= m_state.pages.size()) return {};
    return m_state.pages[m_state.current_page];
}

bool DialogueStepper::CurrentPageFitsBox() const noexcept {
    const StrView page = CurrentPageFullText();
    const auto bounds = m_metrics.BoundsFor(::core::i18n::TextBoxMetrics::kDialogueBandTopY,
                                            ::core::i18n::TextStyle::Normal, ::core::i18n::TextFamily::Dialogue);
    i32 rows = 0;
    usize start = 0u;
    while (start <= page.size()) {
        const usize nl = page.find('\n', start);
        const StrView line = (nl == StrView::npos) ? page.substr(start) : page.substr(start, nl - start);
        const i32 width_px = ::core::i18n::EstimatePixelWidth(line);
        if (width_px > bounds.RowWidth()) return false;
        ++rows;
        if (rows > bounds.max_rows) return false;
        if (nl == StrView::npos) break;
        start = nl + 1u;
    }
    return true;
}

} // namespace bof3::sim_world
