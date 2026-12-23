#include "dialogue_preview.hpp"

#include <bof3/dialogue.hpp>
#include <bof3/scenario_state.hpp>
#include <bof3/systems/localization.hpp>
#include <bof3/types.hpp>

#include "../story/flags.hpp"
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
    const systems::LocalizationCatalog* localization = nullptr;
    std::unique_ptr<DialogueSession> session;

    Impl(ScenarioState& scenario_ref, FlagStore& flags_ref, u32 stock, std::string_view locale_text)
        : scenario(scenario_ref), flags(flags_ref), stock_flags(stock), locale(locale_text),
          session(std::make_unique<DialogueSession>(scenario_ref, flags_ref, stock, locale_text)) {
        session->SetTextResolver(&Impl::ResolveText, this);
    }

    static std::string_view ResolveText(void* user, std::string_view key, std::string_view) noexcept {
        const auto& self = *static_cast<const Impl*>(user);
        if (self.texts) {
            if (const std::string_view found = self.texts->find(key); !found.empty()) return found;
        }
        if (self.localization != nullptr) return self.localization->Resolve(key);
        return {};
    }

    void Disable() {
        auto next = std::make_unique<DialogueSession>(scenario, flags, stock_flags, locale);
        next->SetTextResolver(&Impl::ResolveText, this);
        session = std::move(next);
        texts.reset();
        pack_id.clear();
    }

    std::expected<void, std::string> ChoosePack(DialoguePack pack) {
        if (pack.pack_id.empty()) {
            try {
                Disable();
                return {};
            } catch (const std::exception&) {
                return std::unexpected(std::string("dialogue: out of memory"));
            }
        }
        const auto previous_texts = texts;
        try {
            auto next_texts = std::make_shared<const DialogueTextTable>(std::move(pack.texts));
            const bool active = session->Status() != DialogueStatus::Empty;
            texts = next_texts;
            auto installed = active ? session->Bundle().ReloadStory(std::move(pack.story), nullptr, pack.locale)
                                    : session->Bundle().LoadStory(std::move(pack.story), pack.locale);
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

    std::expected<void, std::string> ChoosePack(std::span<const DialoguePackLayer> layers,
                                                const DialoguePackSelection& selection, DialoguePackLimits limits) {
        if (selection.pack_id.empty()) return clear();
        auto candidate = LoadDialoguePack(layers, selection, limits);
        if (!candidate) return std::unexpected(std::move(candidate.error()));
        return ChoosePack(std::move(*candidate));
    }

    std::expected<void, std::string> clear() { return ChoosePack(DialoguePack{}); }

    bool Accepts(const DialoguePack& pack) const noexcept {
        if (session->Status() == DialogueStatus::Empty) return true;
        const auto* story = session->Bundle().Story();
        return story != nullptr && story->id == pack.story.id;
    }

    std::expected<void, std::string> Request(const DialoguePreviewRequest& request) const {
        if (request.action != DialoguePreviewAction::Start)
            return std::unexpected(std::string("unsupported dialogue preview request"));
        if (pack_id.empty() || !session->Bundle().Loaded())
            return std::unexpected(std::string("no dialogue pack is selected"));
        if (request.pack_id.empty() || request.pack_id != std::string_view(pack_id))
            return std::unexpected("dialogue start request does not name selected pack '" + pack_id + "'");
        if (session->Status() == DialogueStatus::Empty) {
            if (!session->Start()) return std::unexpected(std::string("dialogue story could not start"));
            return {};
        }
        if (session->Presenting()) return std::unexpected(std::string("dialogue preview is already open"));
        const auto reset = session->Bundle().ResetStory();
        if (!reset) return std::unexpected(std::string("dialogue story could not restart"));
        if (!session->Start()) return std::unexpected(std::string("dialogue story could not start"));
        return {};
    }
};

DialoguePreview::DialoguePreview(ScenarioState& scenario, FlagStore& flags, u32 stock_flags, std::string_view locale)
    : m_impl(std::make_unique<Impl>(scenario, flags, stock_flags, locale)) {}

DialoguePreview::~DialoguePreview() = default;
DialoguePreview::DialoguePreview(DialoguePreview&&) noexcept = default;
DialoguePreview& DialoguePreview::operator=(DialoguePreview&&) noexcept = default;

std::expected<void, std::string> DialoguePreview::ChoosePack(std::span<const DialoguePackLayer> layers,
                                                             const DialoguePackSelection& selection,
                                                             DialoguePackLimits limits) {
    return m_impl->ChoosePack(layers, selection, limits);
}

std::expected<void, std::string> DialoguePreview::ChoosePack(DialoguePack pack) {
    return m_impl->ChoosePack(std::move(pack));
}

std::expected<void, std::string> DialoguePreview::clear() {
    return m_impl->clear();
}

std::expected<void, std::string> DialoguePreview::Request(const DialoguePreviewRequest& request) {
    return m_impl->Request(request);
}

bool DialoguePreview::Tick(const sim::InputSnapshot& input) {
    return m_impl->session->Tick(input);
}

void DialoguePreview::Render(sim::RenderFrameOutput& frame, std::span<const sim::RenderImage> art, f32 ratio) const {
    m_impl->session->Render(frame, art, ratio);
}

bool DialoguePreview::Loaded() const noexcept {
    return !m_impl->pack_id.empty() && m_impl->session->Bundle().Loaded();
}

bool DialoguePreview::Started() const noexcept {
    return m_impl->session->Status() != DialogueStatus::Empty;
}

bool DialoguePreview::Presenting() const noexcept {
    return m_impl->session->Presenting();
}

bool DialoguePreview::Accepts(const DialoguePack& pack) const noexcept {
    return m_impl->Accepts(pack);
}

std::string_view DialoguePreview::PackId() const noexcept {
    return m_impl->pack_id;
}
std::string_view DialoguePreview::Locale() const noexcept {
    return m_impl->locale;
}
const DialogueFrame& DialoguePreview::Frame() const noexcept {
    return m_impl->session->Frame();
}
DialogueCursor DialoguePreview::Cursor() const {
    return m_impl->session->Cursor();
}
DialogueStatus DialoguePreview::Status() const noexcept {
    return m_impl->session->Status();
}
const DialogueSession& DialoguePreview::Session() const noexcept {
    return *m_impl->session;
}

void DialoguePreview::SetLocalizationCatalog(const systems::LocalizationCatalog* catalog) noexcept {
    m_impl->localization = catalog;
}

} // namespace bof3
