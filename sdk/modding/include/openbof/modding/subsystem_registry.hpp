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

[[nodiscard]] StrView subsystem_error_name(SubsystemError error) noexcept;

// Returns true for fixed slots and parameterized slots:
// area.<NNN>, chapter.<NN>, boss.<NNN>, magic.<NNN>.
[[nodiscard]] bool is_valid_subsystem_slot(StrView slot) noexcept;

[[nodiscard]] Expected<Str, SubsystemError> format_area_slot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> format_chapter_slot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> format_boss_slot(u32 index);
[[nodiscard]] Expected<Str, SubsystemError> format_magic_slot(u32 index);

// Typed base interface for replaceable engine/game subsystems.
// Concrete subclasses expose `static constexpr core::StrID kTypeTag`.
class ISubsystem {
public:
    virtual ~ISubsystem() = default;

    [[nodiscard]] virtual StrID type_tag() const noexcept = 0;
    [[nodiscard]] virtual StrView impl_id() const noexcept = 0;
    [[nodiscard]] virtual bool available() const noexcept { return true; }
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
    [[nodiscard]] Expected<void, SubsystemError> register_impl(StrView slot, StrView impl_id,
                                                               std::shared_ptr<ISubsystem> impl, i32 priority = 0);

    bool unregister_impl(StrView slot, StrView impl_id);

    [[nodiscard]] Expected<void, SubsystemError> select(StrView slot, StrView impl_id);

    void clear_selection(StrView slot);

    // Resolves the active implementation for `slot`:
    // explicit selection if registered and available, else highest priority
    // tie-broken by earliest registration order, skipping unavailable impls.
    [[nodiscard]] std::shared_ptr<ISubsystem> resolve(StrView slot) const;

    template <class T>
        requires std::derived_from<T, ISubsystem>
    [[nodiscard]] std::shared_ptr<T> resolve_as(StrView slot) const {
        auto impl = resolve(slot);
        if (!impl || impl->type_tag() != T::kTypeTag) return nullptr;
        return std::static_pointer_cast<T>(std::move(impl));
    }

    // Sorted by priority descending, then registration_order ascending.
    [[nodiscard]] std::vector<SubsystemInfo> list(StrView slot) const;

    // Sorted lexicographically ascending.
    [[nodiscard]] std::vector<Str> list_slots() const;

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

    [[nodiscard]] SlotEntry* find_slot(StrView slot) noexcept;
    [[nodiscard]] const SlotEntry* find_slot(StrView slot) const noexcept;

    std::vector<SlotEntry> slots_; // kept sorted by slot name
    u64 next_order_ = 1u;
};

} // namespace openbof
