#include "dialogue_preview.hpp"

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/types.hpp>

#include "../flags.hpp"
#include "dialogue_session.hpp"

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace bof3 {

struct DialoguePreview::Impl {
    ScenarioState& scenario;
    FlagStore& flags;
    u32 stock_flags;
    std::string locale;
    std::string pack_id;
    std::shared_ptr<const DialogueTextTable> texts;
    std::unique_ptr<DialogueSession> session;

    Impl(ScenarioState& scenario_ref, FlagStore& flags_ref, u32 stock, std::string_view locale_text)
        : scenario(scenario_ref), flags(flags_ref), stock_flags(stock), locale(locale_text),
          session(std::make_unique<DialogueSession>(scenario_ref, flags_ref, stock, locale_text)) {
        session->set_text_resolver(&Impl::resolve_text, this);
    }

    static std::string_view resolve_text(void* user, std::string_view key, std::string_view) noexcept {
        const auto& self = *static_cast<const Impl*>(user);
        if (!self.texts) return {};
        return self.texts->find(key);
    }

    void disable() {
        auto next = std::make_unique<DialogueSession>(scenario, flags, stock_flags, locale);
        next->set_text_resolver(&Impl::resolve_text, this);
        session = std::move(next);
        texts.reset();
        pack_id.clear();
    }

    std::expected<void, std::string> choose_pack(DialoguePack pack) {
        if (pack.pack_id.empty()) {
            try {
                disable();
                return {};
            } catch (const std::exception&) {
                return std::unexpected(std::string("dialogue: out of memory"));
            }
        }
        const auto previous_texts = texts;
        try {
            auto next_texts = std::make_shared<const DialogueTextTable>(std::move(pack.texts));
            const bool active = session->status() != DialogueStatus::Empty;
            texts = next_texts;
            auto installed = active ? session->bundle().reload_story(std::move(pack.story), nullptr, pack.locale)
                                    : session->bundle().load_story(std::move(pack.story), pack.locale);
            if (!installed) {
                texts = previous_texts;
                return std::unexpected("dialogue pack '" + pack.pack_id + "': " + installed.error());
            }
            pack_id = std::move(pack.pack_id);
            locale = std::move(pack.locale);
            return {};
        } catch (const std::exception&) {
            texts = previous_texts;
            return std::unexpected(std::string("dialogue: out of memory"));
        }
    }

    std::expected<void, std::string> choose_pack(std::span<const DialoguePackLayer> layers,
                                                 const DialoguePackSelection& selection, DialoguePackLimits limits) {
        if (selection.pack_id.empty()) return clear();
        auto candidate = load_dialogue_pack(layers, selection, limits);
        if (!candidate) return std::unexpected(std::move(candidate.error()));
        return choose_pack(std::move(*candidate));
    }

    std::expected<void, std::string> clear() { return choose_pack(DialoguePack{}); }

    bool accepts(const DialoguePack& pack) const noexcept {
        if (session->status() == DialogueStatus::Empty) return true;
        const auto* story = session->bundle().story();
        return story != nullptr && story->id == pack.story.id;
    }

    std::expected<void, std::string> request(const DialoguePreviewRequest& request) const {
        if (request.action != DialoguePreviewAction::Start)
            return std::unexpected(std::string("unsupported dialogue preview request"));
        if (pack_id.empty() || !session->bundle().loaded())
            return std::unexpected(std::string("no dialogue pack is selected"));
        if (request.pack_id.empty() || request.pack_id != std::string_view(pack_id))
            return std::unexpected("dialogue start request does not name selected pack '" + pack_id + "'");
        if (session->status() == DialogueStatus::Empty) {
            if (!session->start()) return std::unexpected(std::string("dialogue story could not start"));
            return {};
        }
        if (session->presenting()) return std::unexpected(std::string("dialogue preview is already open"));
        const auto reset = session->bundle().reset_story();
        if (!reset) return std::unexpected(std::string("dialogue story could not restart"));
        if (!session->start()) return std::unexpected(std::string("dialogue story could not start"));
        return {};
    }
};

DialoguePreview::DialoguePreview(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : impl_(std::make_unique<Impl>(scenario, flags, stock_flags, locale)) {}

DialoguePreview::~DialoguePreview() = default;
DialoguePreview::DialoguePreview(DialoguePreview&&) noexcept = default;
DialoguePreview& DialoguePreview::operator=(DialoguePreview&&) noexcept = default;

std::expected<void, std::string> DialoguePreview::choose_pack(std::span<const DialoguePackLayer> layers,
                                                              const DialoguePackSelection& selection,
                                                              DialoguePackLimits limits) {
    return impl_->choose_pack(layers, selection, limits);
}

std::expected<void, std::string> DialoguePreview::choose_pack(DialoguePack pack) {
    return impl_->choose_pack(std::move(pack));
}

std::expected<void, std::string> DialoguePreview::clear() {
    return impl_->clear();
}

std::expected<void, std::string> DialoguePreview::request(const DialoguePreviewRequest& request) {
    return impl_->request(request);
}

bool DialoguePreview::tick(const engine::sim::InputSnapshot& input) {
    return impl_->session->tick(input);
}

void DialoguePreview::render(engine::sim::RenderFrameOutput& frame, std::span<const engine::sim::RenderImage> art,
                             f32 ratio) const {
    impl_->session->render(frame, art, ratio);
}

bool DialoguePreview::loaded() const noexcept {
    return !impl_->pack_id.empty() && impl_->session->bundle().loaded();
}

bool DialoguePreview::started() const noexcept {
    return impl_->session->status() != DialogueStatus::Empty;
}

bool DialoguePreview::presenting() const noexcept {
    return impl_->session->presenting();
}

bool DialoguePreview::accepts(const DialoguePack& pack) const noexcept {
    return impl_->accepts(pack);
}

std::string_view DialoguePreview::pack_id() const noexcept {
    return impl_->pack_id;
}
std::string_view DialoguePreview::locale() const noexcept {
    return impl_->locale;
}
const DialogueFrame& DialoguePreview::frame() const noexcept {
    return impl_->session->frame();
}
DialogueCursor DialoguePreview::cursor() const {
    return impl_->session->cursor();
}
DialogueStatus DialoguePreview::status() const noexcept {
    return impl_->session->status();
}
const DialogueSession& DialoguePreview::session() const noexcept {
    return *impl_->session;
}

} // namespace bof3
