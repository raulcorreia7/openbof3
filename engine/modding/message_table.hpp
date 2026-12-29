#pragma once

// Immutable leased localization MessageTable supporting key-level deep-merge UTF-8 TOML overlays
// and key deletion. Callers always receive a scoped MessageLease pinning the immutable snapshot,
// preventing dangling StrView lifetimes across live ReloadMods swaps.

#include <engine/core/constants.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/modding/conflicts.hpp>

#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace modding {

struct MessageSnapshot {
    core::u64 generation = 0u;
    core::Str locale{};
    core::StringMap<core::Str> entries{};
    std::vector<ConflictDiagnostic> conflicts{};
};

// Scoped lease pinning the immutable MessageSnapshot backing `text`.
// Never detach `text` past the lifetime of this MessageLease.
struct MessageLease {
    std::shared_ptr<const MessageSnapshot> snapshot{};
    core::StrView text{};

    [[nodiscard]] bool Valid() const noexcept { return snapshot != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] core::u64 Generation() const noexcept { return snapshot != nullptr ? snapshot->generation : 0u; }
};

inline constexpr core::usize kMaxSingleCatalogBytes = std::numeric_limits<core::usize>::max();
inline constexpr core::usize kMaxAggregateCatalogBytes = std::numeric_limits<core::usize>::max();

enum class MessageLayerSource : core::u8 {
    Fallback = 0,
    Language = 1,
    Local = 2,
    Mod = 3,
    Script = 4,
};

struct MessageLayerInput {
    core::Str pack_id{};
    core::i32 priority = 0;
    core::StrView toml_text{};
    MessageLayerSource source = MessageLayerSource::Mod;
};

class MessageTable {
public:
    MessageTable() : m_snapshot(std::make_shared<const MessageSnapshot>()) {}

    // Returns a scoped MessageLease pinning the immutable snapshot backing the resolved text.
    [[nodiscard]] MessageLease Lookup(core::StrView key) const {
        auto snap = Snapshot();
        if (snap == nullptr) return {};
        const auto it = snap->entries.find(key);
        if (it == snap->entries.end()) return {};
        return MessageLease{std::move(snap), core::StrView{it->second}};
    }

    [[nodiscard]] std::shared_ptr<const MessageSnapshot> Snapshot() const {
        std::shared_lock lock(m_mutex);
        return m_snapshot;
    }

    [[nodiscard]] core::u64 Generation() const {
        const auto snap = Snapshot();
        return snap != nullptr ? snap->generation : 0u;
    }

    [[nodiscard]] core::usize Size() const {
        const auto snap = Snapshot();
        return snap != nullptr ? snap->entries.size() : 0u;
    }

    // Atomically swaps in a pre-built map (inline so simulation/game modules can publish directly).
    core::u64 PublishEntries(core::StringMap<core::Str> entries, core::Str locale = "en",
                             std::vector<ConflictDiagnostic> conflicts = {}) {
        std::unique_lock lock(m_mutex);
        const core::u64 next_gen = (m_snapshot != nullptr ? m_snapshot->generation : 0u) + 1u;
        auto next = std::make_shared<MessageSnapshot>();
        next->generation = next_gen;
        next->locale = std::move(locale);
        next->entries = std::move(entries);
        next->conflicts = std::move(conflicts);
        m_snapshot = std::move(next);
        return next_gen;
    }

    // Deep-merges UTF-8 TOML layers with key deletion and pack-blame tracking.
    // Preserves the previous snapshot untouched on any parse or UTF-8 validation error.
    [[nodiscard]] core::Expected<core::u64, core::Str> ReloadFromTomlLayers(core::Span<const MessageLayerInput> layers,
                                                                            core::StrView locale = "en");

    [[nodiscard]] core::Expected<core::u64, core::Str> ReloadFromTomlTexts(core::Span<const core::StrView> toml_layers,
                                                                           core::StrView locale = "en");

private:
    mutable std::shared_mutex m_mutex{};
    std::shared_ptr<const MessageSnapshot> m_snapshot{};
};

} // namespace modding
