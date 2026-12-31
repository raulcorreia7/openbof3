#pragma once

// Pure headless C++23 Dialogue/Text script stepper integrated with
// engine/core/i18n/LocalizationCatalog and TextBoxMetrics.
// Strict --vanilla bypass preserves retail dialogue text byte-for-byte verbatim.

#include <bof3/data/prototype_schema.hpp>
#include <engine/core/i18n/catalog.hpp>
#include <engine/core/i18n/text_metrics.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace bof3::sim_world {

using ::core::i32;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

enum class DialogueStepMode : u8 {
    Idle = 0u,
    Revealing,
    WaitingPage,
    WaitingChoice,
    Finished,
};

struct DialogueStepperConfig {
    bool vanilla_bypass = false;
    u32 clusters_per_tick = 2u;
    i32 viewport_width = ::core::i18n::TextBoxMetrics::kViewportWidth;
};

struct DialogueStepState {
    Str dialogue_id{};
    Str i18n_key{};
    Str resolved_text{};
    std::vector<Str> pages{};
    std::vector<Str> choices{};
    usize current_page = 0u;
    usize revealed_clusters = 0u;
    usize total_page_clusters = 0u;
    i32 selected_choice = -1;
    DialogueStepMode mode = DialogueStepMode::Idle;
    bool translated = false;
    u64 catalog_revision = 0u;
};

class DialogueStepper {
public:
    explicit DialogueStepper(DialogueStepperConfig config = {}) noexcept;

    void AttachCatalog(const ::core::i18n::LocalizationCatalog* catalog) noexcept { m_catalog = catalog; }
    void SetVanillaBypass(bool vanilla) noexcept { m_config.vanilla_bypass = vanilla; }
    [[nodiscard]] bool IsVanillaBypass() const noexcept { return m_config.vanilla_bypass; }
    void SetClustersPerTick(u32 clusters) noexcept { m_config.clusters_per_tick = clusters > 0u ? clusters : 1u; }
    void SetViewportWidth(i32 width) noexcept;

    // Canonical i18n key format for dialogue prototypes: "game.text.dialogue.<area_path>.<slot>".
    [[nodiscard]] static Str MakeCanonicalKey(StrView area_path, u32 message_slot);

    [[nodiscard]] bool Start(const data::DialoguePrototype& proto, Span<const ::core::i18n::FormatArg> args = {},
                             StrView override_i18n_key = {});
    [[nodiscard]] bool StartRaw(StrView dialogue_id, StrView i18n_key, StrView retail_text,
                                Span<const Str> retail_choices = {}, Span<const ::core::i18n::FormatArg> args = {});

    void Tick(u32 ticks = 1u);
    void Confirm();
    [[nodiscard]] bool SelectChoice(usize index) noexcept;
    void Reset() noexcept;

    [[nodiscard]] Str VisiblePageText() const;
    [[nodiscard]] StrView CurrentPageFullText() const noexcept;
    [[nodiscard]] bool CurrentPageFitsBox() const noexcept;
    [[nodiscard]] const DialogueStepState& State() const noexcept { return m_state; }

private:
    void PreparePage(usize page_index);
    [[nodiscard]] Str ResolveString(StrView key, StrView retail_fallback, Span<const ::core::i18n::FormatArg> args,
                                    bool& out_translated) const;

    DialogueStepperConfig m_config{};
    const ::core::i18n::LocalizationCatalog* m_catalog = nullptr;
    ::core::i18n::TextBoxMetrics m_metrics{};
    DialogueStepState m_state{};
};

} // namespace bof3::sim_world
