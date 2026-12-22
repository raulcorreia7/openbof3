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

std::expected<DialogueStory, std::string> parse_owned(std::string_view source) {
    try {
        auto parsed = parse_dialogue(source);
        if (!parsed) return std::unexpected(std::move(parsed.error()));
        return std::move(*parsed);
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

std::expected<std::string, std::string> read_source(const io::vfs& library, std::string_view path, usize max_bytes) {
    auto source = io::read_text(library, path, max_bytes);
    if (!source) {
        return std::unexpected(std::string(path) + ": " + std::string(io::vfs_error_name(source.error())));
    }
    return *source;
}

std::expected<void, std::string> preserve_named_state(const DialogueState& previous, DialogueState& next,
                                                      const DialogueStory& story) {
    std::vector<DialogueWrite> carry;
    carry.reserve(previous.named_flags().size() + previous.named_variables().size());
    for (const auto& entry : previous.named_flags()) {
        if (!next.register_flag(entry.key)) return std::unexpected("dialogue: cannot preserve named flag");
        carry.push_back({.key = entry.key, .kind = DialogueValueKind::Flag, .flag = entry.value});
    }
    for (const auto& entry : previous.named_variables()) {
        if (!next.register_variable(entry.key)) return std::unexpected("dialogue: cannot preserve named variable");
        carry.push_back({.value = entry.value, .key = entry.key, .kind = DialogueValueKind::Variable});
    }
    next.register_story(story);
    if (!carry.empty() && !next.commit(carry)) return std::unexpected("dialogue: cannot preserve named state");
    return {};
}

} // namespace

DialogueBundle::DialogueBundle(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : scenario_(&scenario), flags_(&flags), stock_flags_(stock_flags), locale_(locale) {}

DialogueBundle::~DialogueBundle() = default;

DialogueBundle::DialogueBundle(DialogueBundle&& other) noexcept
    : scenario_(other.scenario_), flags_(other.flags_), stock_flags_(other.stock_flags_),
      locale_(std::move(other.locale_)), resolver_(other.resolver_), resolver_user_(other.resolver_user_),
      menu_(std::move(other.menu_)), idle_frame_(), story_(std::move(other.story_)), state_(std::move(other.state_)),
      runner_(std::move(other.runner_)) {
    other.scenario_ = nullptr;
    other.flags_ = nullptr;
    other.stock_flags_ = 0;
    other.resolver_ = nullptr;
    other.resolver_user_ = nullptr;
}

DialogueBundle& DialogueBundle::operator=(DialogueBundle&& other) noexcept {
    if (this == &other) return *this;
    runner_ = std::move(other.runner_);
    state_ = std::move(other.state_);
    story_ = std::move(other.story_);
    menu_ = std::move(other.menu_);
    idle_frame_ = DialogueFrame{};
    scenario_ = other.scenario_;
    flags_ = other.flags_;
    stock_flags_ = other.stock_flags_;
    locale_ = std::move(other.locale_);
    resolver_ = other.resolver_;
    resolver_user_ = other.resolver_user_;
    other.scenario_ = nullptr;
    other.flags_ = nullptr;
    other.stock_flags_ = 0;
    other.resolver_ = nullptr;
    other.resolver_user_ = nullptr;
    other.locale_.clear();
    return *this;
}

void DialogueBundle::set_text_resolver(TextResolver resolver, void* user) {
    resolver_ = resolver;
    resolver_user_ = user;
    if (state_) state_->set_text_resolver(resolver_, resolver_user_);
    if (runner_) (void)runner_->refresh();
}

bool DialogueBundle::set_locale(std::string_view locale) {
    std::string next(locale);
    if (!story_ || !state_ || !runner_) {
        locale_ = std::move(next);
        return true;
    }
    try {
        auto next_runner = std::make_unique<DialogueRunner>(*story_, state_->context(next));
        const DialogueCursor current = runner_->cursor();
        const bool started = current.status != DialogueStatus::Empty;
        if (started && !next_runner->resume(current)) return false;
        DialogueMenu next_menu = menu_;
        if (started) {
            if (!next_menu.resume(next_runner->frame())) return false;
        } else {
            next_menu.reset();
        }
        locale_ = std::move(next);
        runner_ = std::move(next_runner);
        menu_ = std::move(next_menu);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

std::expected<void, std::string> DialogueBundle::install(DialogueStory candidate, const DialogueCursor* resume_at,
                                                         bool resume_current, std::string_view locale) {
    try {
        auto next_story = std::make_unique<DialogueStory>(std::move(candidate));
        DialogueCursor target;
        bool have_target = false;
        if (resume_at) {
            target = *resume_at;
            have_target = true;
        } else if (resume_current && runner_) {
            target = runner_->cursor();
            have_target = target.status != DialogueStatus::Empty;
        }

        auto next_state = std::make_unique<DialogueState>(*scenario_, *flags_, stock_flags_);
        next_state->set_text_resolver(resolver_, resolver_user_);
        if (resume_current && state_) {
            if (auto preserved = preserve_named_state(*state_, *next_state, *next_story); !preserved) return preserved;
        } else {
            next_state->register_story(*next_story);
        }

        const std::string_view next_locale = locale.empty() ? std::string_view(locale_) : locale;
        auto next_runner = std::make_unique<DialogueRunner>(*next_story, next_state->context(next_locale));
        DialogueMenu next_menu = menu_;
        next_menu.reset();
        if (have_target) {
            if (!next_runner->resume(target)) return std::unexpected("dialogue: cursor cannot resume");
            if (!next_menu.resume(next_runner->frame())) return std::unexpected("dialogue: cursor cannot present");
        }
        if (!locale.empty()) locale_.assign(locale);
        menu_ = std::move(next_menu);
        runner_ = std::move(next_runner);
        state_ = std::move(next_state);
        story_ = std::move(next_story);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

std::expected<void, std::string> DialogueBundle::load_story(DialogueStory story, std::string_view locale) {
    return install(std::move(story), nullptr, false, locale);
}

std::expected<void, std::string> DialogueBundle::load_source(std::string_view source) {
    auto story = parse_owned(source);
    if (!story) return std::unexpected(std::move(story.error()));
    return load_story(std::move(*story));
}

std::expected<void, std::string> DialogueBundle::load(const io::vfs& library, std::string_view path, usize max_bytes) {
    auto source = read_source(library, path, max_bytes);
    if (!source) return std::unexpected(std::move(source.error()));
    auto result = load_source(*source);
    if (!result) return std::unexpected(std::string(path) + ": " + result.error());
    return {};
}

std::expected<void, std::string> DialogueBundle::reload_story(DialogueStory story, const DialogueCursor* resume_at,
                                                              std::string_view locale) {
    return install(std::move(story), resume_at, true, locale);
}

std::expected<void, std::string> DialogueBundle::reload_source(std::string_view source,
                                                               const DialogueCursor* resume_at) {
    auto story = parse_owned(source);
    if (!story) return std::unexpected(std::move(story.error()));
    return reload_story(std::move(*story), resume_at);
}

std::expected<void, std::string> DialogueBundle::reload(const io::vfs& library, std::string_view path, usize max_bytes,
                                                        const DialogueCursor* resume_at) {
    auto source = read_source(library, path, max_bytes);
    if (!source) return std::unexpected(std::move(source.error()));
    auto result = reload_source(*source, resume_at);
    if (!result) return std::unexpected(std::string(path) + ": " + result.error());
    return {};
}

std::expected<void, std::string> DialogueBundle::reset_story() {
    if (!loaded() || !scenario_ || !flags_) return std::unexpected("dialogue: no narrative");
    try {
        auto next_state = std::make_unique<DialogueState>(*scenario_, *flags_, stock_flags_);
        next_state->set_text_resolver(resolver_, resolver_user_);
        next_state->register_story(*story_);
        auto next_runner = std::make_unique<DialogueRunner>(*story_, next_state->context(locale_));
        DialogueMenu next_menu = menu_;
        next_menu.reset();
        menu_ = std::move(next_menu);
        runner_ = std::move(next_runner);
        state_ = std::move(next_state);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected("dialogue: out of memory");
    } catch (const std::exception& error) {
        return std::unexpected(std::string("dialogue: ") + error.what());
    }
}

} // namespace bof3
