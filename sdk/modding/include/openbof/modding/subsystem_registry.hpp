#pragma once

// Typed subsystem registry with fixed and parameterized slots,
// explicit selection overrides, and deterministic priority/order fallback.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <concepts>
#include <memory>
#include <utility>
#include <vector>

namespace openbof {

using core::Expected;
using core::i32;
using core::Str;
using core::StrID;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

namespace subsystem_slots {
inline constexpr StrView kUIBackend = "ui.backend";
inline constexpr StrView kUIHud = "ui.hud";
inline constexpr StrView kUIMenu = "ui.menu";
inline constexpr StrView kBattleRules = "battle.rules";
inline constexpr StrView kRenderPostFX = "render.postfx";
inline constexpr StrView kAudioMixer = "audio.mixer";
inline constexpr StrView kClientFeedback = "client.feedback";
inline constexpr StrView kClientNotifications = "client.notifications";
inline constexpr StrView kGameMode = "game.mode";

inline constexpr StrView kAreaPrefix = "area.";
inline constexpr StrView kChapterPrefix = "chapter.";
inline constexpr StrView kBossPrefix = "boss.";
inline constexpr StrView kMagicPrefix = "magic.";

inline constexpr usize kAreaDigits = 3u;
inline constexpr usize kChapterDigits = 2u;
inline constexpr usize kBossDigits = 3u;
inline constexpr usize kMagicDigits = 3u;
} // namespace subsystem_slots

enum class SubsystemError : u8 {
    InvalidSlot,
    EmptyImplID,
    DuplicateImpl,
    NotFound,
    TypeMismatch,
    Unavailable,
};

[[nodiscard]] StrView SubsystemErrorName(SubsystemError error) noexcept;

// Returns true for built-in fixed slots and parameterized slots:
// area.<NNN>, chapter.<NN>, boss.<NNN>, magic.<NNN>.
[[nodiscard]] bool IsValidBuiltinSubsystemSlot(StrView slot) noexcept;

// Returns true for valid custom/modded dotted slots (e.g. "mod.custom", "combat.affix_engine").
// Rejects empty strings, malformed built-in prefixes, empty segments, and invalid characters.
[[nodiscard]] bool IsValidCustomSubsystemSlot(StrView slot) noexcept;

// Returns true for any valid built-in or custom/modded subsystem slot.
[[nodiscard]] bool IsValidSubsystemSlot(StrView slot) noexcept;

[[nodiscard]] Expected<Str, SubsystemError> FormatAreaSlot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> FormatChapterSlot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> FormatBossSlot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> FormatMagicSlot(u32 index);

// Typed base interface for replaceable engine/game subsystems.
// Concrete subclasses expose `static constexpr core::StrID kTypeTag`.
class ISubsystem {
public:
    virtual ~ISubsystem() = default;

    [[nodiscard]] virtual StrID TypeTag() const noexcept = 0;
    [[nodiscard]] virtual StrView ImplId() const noexcept = 0;
    [[nodiscard]] virtual bool Available() const noexcept { return true; }
};

struct SubsystemInfo {
    Str slot;
    Str impl_id;
    i32 priority = 0;
    u64 registration_order = 0u;
    StrID type_tag{};
    bool available = true;
};

class SubsystemRegistry {
public:
    [[nodiscard]] Expected<void, SubsystemError> RegisterImpl(StrView slot, StrView impl_id,
                                                              std::shared_ptr<ISubsystem> impl, i32 priority = 0);

    bool UnregisterImpl(StrView slot, StrView impl_id);

    [[nodiscard]] Expected<void, SubsystemError> Select(StrView slot, StrView impl_id);

    void ClearSelection(StrView slot);

    // Resolves the active implementation for `slot`:
    // explicit selection if registered and available, else highest priority
    // tie-broken by earliest registration order, skipping unavailable impls.
    [[nodiscard]] std::shared_ptr<ISubsystem> Resolve(StrView slot) const;

    // Returns all available implementations for `slot` in deterministic resolution order:
    // explicit selection first (when registered and available), followed by remaining
    // available implementations sorted by priority descending, then registration order ascending.
    [[nodiscard]] std::vector<std::shared_ptr<ISubsystem>> ResolveChain(StrView slot) const;

    template <class T>
        requires std::derived_from<T, ISubsystem>
    [[nodiscard]] std::shared_ptr<T> ResolveAs(StrView slot) const {
        auto impl = Resolve(slot);
        if (!impl || impl->TypeTag() != T::kTypeTag) return nullptr;
        return std::static_pointer_cast<T>(std::move(impl));
    }

    template <class T>
        requires std::derived_from<T, ISubsystem>
    [[nodiscard]] std::vector<std::shared_ptr<T>> ResolveChainAs(StrView slot) const {
        std::vector<std::shared_ptr<T>> out;
        for (auto& impl : ResolveChain(slot)) {
            if (impl && impl->TypeTag() == T::kTypeTag) {
                out.push_back(std::static_pointer_cast<T>(std::move(impl)));
            }
        }
        return out;
    }

    // Sorted by priority descending, then registration_order ascending.
    [[nodiscard]] std::vector<SubsystemInfo> List(StrView slot) const;

    // Sorted lexicographically ascending.
    [[nodiscard]] std::vector<Str> ListSlots() const;

private:
    struct ImplEntry {
        Str impl_id;
        std::shared_ptr<ISubsystem> impl;
        i32 priority = 0;
        u64 registration_order = 0u;
    };

    struct SlotEntry {
        Str slot;
        Str selected_impl_id;
        std::vector<ImplEntry> impls;
    };

    [[nodiscard]] SlotEntry* FindSlot(StrView slot) noexcept;
    [[nodiscard]] const SlotEntry* FindSlot(StrView slot) const noexcept;

    std::vector<SlotEntry> m_slots; // kept sorted by slot name
    u64 m_next_order = 1u;
};

} // namespace openbof
