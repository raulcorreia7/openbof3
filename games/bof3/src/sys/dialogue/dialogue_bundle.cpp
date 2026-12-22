#include "dialogue_bundle.hpp"

#include <engine/base/io/vfs.hpp>

#include "dialogue_data.hpp"

#include <exception>
#include <expected>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

std::expected<DialogueStory, std::string> ParseOwned(std::string_view source) {
    try {
        auto parsed = ParseDialogue(source);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        return std::move(*parsed);
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

std::expected<std::string, std::string> ReadSource(const io::Vfs& library, std::string_view path, usize max_bytes) {
    auto source = io::ReadText(library, path, max_bytes);
    if (!source) {
        return std::unexpected(std::string(path) + ": " + std::string(io::VfsErrorName(source.error())));
    }
    return *source;
}

std::expected<void, std::string> PreserveNamedState(const DialogueState& previous, DialogueState& next,
                                                    const DialogueStory& story) {
    std::vector<DialogueWrite> carry;
    carry.reserve(previous.NamedFlags().size() + previous.NamedVariables().size());
    for (const auto& entry : previous.NamedFlags()) {
        if (!next.RegisterFlag(entry.key)) return std::unexpected("dialogue: cannot preserve named flag");
        carry.push_back({.key = entry.key, .kind = DialogueValueKind::Flag, .flag = entry.value});
    }
    for (const auto& entry : previous.NamedVariables()) {
        if (!next.RegisterVariable(entry.key)) return std::unexpected("dialogue: cannot preserve named variable");
        carry.push_back({.value = entry.value, .key = entry.key, .kind = DialogueValueKind::Variable});
    }
    next.RegisterStory(story);
    if (!carry.empty() && !next.Commit(carry)) return std::unexpected("dialogue: cannot preserve named state");
    return {};
}

} // namespace

DialogueBundle::DialogueBundle(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : m_scenario(&scenario), m_flags(&flags), m_stock_flags(stock_flags), m_locale(locale) {}

DialogueBundle::~DialogueBundle() = default;

DialogueBundle::DialogueBundle(DialogueBundle&& other) noexcept
    : m_scenario(other.m_scenario), m_flags(other.m_flags), m_stock_flags(other.m_stock_flags),
      m_locale(std::move(other.m_locale)), m_resolver(other.m_resolver), m_resolver_user(other.m_resolver_user),
      m_menu(std::move(other.m_menu)), m_idle_frame(), m_story(std::move(other.m_story)),
      m_state(std::move(other.m_state)), m_runner(std::move(other.m_runner)) {
    other.m_scenario = nullptr;
    other.m_flags = nullptr;
    other.m_stock_flags = 0;
    other.m_resolver = nullptr;
    other.m_resolver_user = nullptr;
}

DialogueBundle& DialogueBundle::operator=(DialogueBundle&& other) noexcept {
    if (this == &other) return *this;
    m_runner = std::move(other.m_runner);
    m_state = std::move(other.m_state);
    m_story = std::move(other.m_story);
    m_menu = std::move(other.m_menu);
    m_idle_frame = DialogueFrame{};
    m_scenario = other.m_scenario;
    m_flags = other.m_flags;
    m_stock_flags = other.m_stock_flags;
    m_locale = std::move(other.m_locale);
    m_resolver = other.m_resolver;
    m_resolver_user = other.m_resolver_user;
    other.m_scenario = nullptr;
    other.m_flags = nullptr;
    other.m_stock_flags = 0;
    other.m_resolver = nullptr;
    other.m_resolver_user = nullptr;
    other.m_locale.clear();
    return *this;
}

void DialogueBundle::SetTextResolver(TextResolver resolver, void* user) {
    m_resolver = resolver;
    m_resolver_user = user;
    if (m_state) m_state->SetTextResolver(m_resolver, m_resolver_user);
    if (m_runner) (void)m_runner->Refresh();
}

bool DialogueBundle::SetLocale(std::string_view locale) {
    std::string next(locale);
    if (!m_story || !m_state || !m_runner) {
        m_locale = std::move(next);
        return true;
    }
    try {
        auto next_runner = std::make_unique<DialogueRunner>(*m_story, m_state->Context(next));
        const DialogueCursor current = m_runner->Cursor();
        const bool started = current.status != DialogueStatus::Empty;
        if (started && !next_runner->Resume(current)) return false;
        DialogueMenu next_menu = m_menu;
        if (started) {
            if (!next_menu.Resume(next_runner->Frame())) return false;
        } else {
            next_menu.Reset();
        }
        m_locale = std::move(next);
        m_runner = std::move(next_runner);
        m_menu = std::move(next_menu);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::expected<void, std::string> DialogueBundle::Install(DialogueStory candidate, const DialogueCursor* resume_at,
                                                         bool resume_current, std::string_view locale) {
    try {
        auto next_story = std::make_unique<DialogueStory>(std::move(candidate));
        DialogueCursor target;
        bool have_target = false;
        if (resume_at) {
            target = *resume_at;
            have_target = true;
        } else if (resume_current && m_runner) {
            target = m_runner->Cursor();
            have_target = target.status != DialogueStatus::Empty;
        }

        auto next_state = std::make_unique<DialogueState>(*m_scenario, *m_flags, m_stock_flags);
        next_state->SetTextResolver(m_resolver, m_resolver_user);
        if (resume_current && m_state) {
            if (auto preserved = PreserveNamedState(*m_state, *next_state, *next_story); !preserved) return preserved;
        } else {
            next_state->RegisterStory(*next_story);
        }

        const std::string_view next_locale = locale.empty() ? std::string_view(m_locale) : locale;
        auto next_runner = std::make_unique<DialogueRunner>(*next_story, next_state->Context(next_locale));
        DialogueMenu next_menu = m_menu;
        next_menu.Reset();
        if (have_target) {
            if (!next_runner->Resume(target)) return std::unexpected("dialogue: cursor cannot resume");
            if (!next_menu.Resume(next_runner->Frame())) return std::unexpected("dialogue: cursor cannot present");
        }
        if (!locale.empty()) m_locale.assign(locale);
        m_menu = std::move(next_menu);
        m_runner = std::move(next_runner);
        m_state = std::move(next_state);
        m_story = std::move(next_story);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

std::expected<void, std::string> DialogueBundle::LoadStory(DialogueStory story, std::string_view locale) {
    return Install(std::move(story), nullptr, false, locale);
}

std::expected<void, std::string> DialogueBundle::LoadSource(std::string_view source) {
    auto story = ParseOwned(source);
    if (!story) return std::unexpected(std::move(story.error()));
    return LoadStory(std::move(*story));
}

std::expected<void, std::string> DialogueBundle::Load(const io::Vfs& library, std::string_view path, usize max_bytes) {
    auto source = ReadSource(library, path, max_bytes);
    if (!source) return std::unexpected(std::move(source.error()));
    auto result = LoadSource(*source);
    if (!result) return std::unexpected(std::string(path) + ": " + result.error());
    return {};
}

std::expected<void, std::string> DialogueBundle::ReloadStory(DialogueStory story, const DialogueCursor* resume_at,
                                                             std::string_view locale) {
    return Install(std::move(story), resume_at, true, locale);
}

std::expected<void, std::string> DialogueBundle::ReloadSource(std::string_view source,
                                                              const DialogueCursor* resume_at) {
    auto story = ParseOwned(source);
    if (!story) return std::unexpected(std::move(story.error()));
    return ReloadStory(std::move(*story), resume_at);
}

std::expected<void, std::string> DialogueBundle::Reload(const io::Vfs& library, std::string_view path, usize max_bytes,
                                                        const DialogueCursor* resume_at) {
    auto source = ReadSource(library, path, max_bytes);
    if (!source) return std::unexpected(std::move(source.error()));
    auto result = ReloadSource(*source, resume_at);
    if (!result) return std::unexpected(std::string(path) + ": " + result.error());
    return {};
}

std::expected<void, std::string> DialogueBundle::ResetStory() {
    if (!Loaded() || !m_scenario || !m_flags) return std::unexpected("dialogue: no narrative");
    try {
        auto next_state = std::make_unique<DialogueState>(*m_scenario, *m_flags, m_stock_flags);
        next_state->SetTextResolver(m_resolver, m_resolver_user);
        next_state->RegisterStory(*m_story);
        auto next_runner = std::make_unique<DialogueRunner>(*m_story, next_state->Context(m_locale));
        DialogueMenu next_menu = m_menu;
        next_menu.Reset();
        m_menu = std::move(next_menu);
        m_runner = std::move(next_runner);
        m_state = std::move(next_state);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

} // namespace bof3
