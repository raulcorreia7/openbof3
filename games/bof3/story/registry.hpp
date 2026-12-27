#pragma once

// [bof3:story.registry] Generic deterministic registry for story programs (scenarios, areas, bosses, spells, chars).

#include <bof3/assets/schema/types.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>
#include <vector>

namespace bof3::story {

using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

template <typename ProgramT> class ProgramRegistry {
public:
    struct Entry {
        u32 id = 0u;
        Str name{};
        ProgramT program{};
    };

    bool Register(u32 id, StrView name, ProgramT program) {
        const auto pos = LowerBoundId(id);
        if (pos != m_by_id.end() && pos->first == id) {
            return false;
        }
        const usize index = m_entries.size();
        m_entries.push_back(Entry{.id = id, .name = Str{name}, .program = std::move(program)});
        m_by_id.insert(pos, {id, index});
        return true;
    }

    // Inserts a new entry (returns true) or replaces an existing entry with the same ID (returns false).
    bool Upsert(u32 id, StrView name, ProgramT program) {
        const auto pos = LowerBoundId(id);
        if (pos != m_by_id.end() && pos->first == id) {
            auto& entry = m_entries[pos->second];
            entry.name = Str{name};
            entry.program = std::move(program);
            return false;
        }
        const usize index = m_entries.size();
        m_entries.push_back(Entry{.id = id, .name = Str{name}, .program = std::move(program)});
        m_by_id.insert(pos, {id, index});
        return true;
    }

    template <typename EnumT>
        requires std::is_enum_v<EnumT>
    bool Upsert(EnumT id, StrView name, ProgramT program) {
        return Upsert(static_cast<u32>(std::to_underlying(id)), name, std::move(program));
    }

    bool Remove(u32 id) {
        const auto pos = LowerBoundId(id);
        if (pos == m_by_id.end() || pos->first != id) {
            return false;
        }
        const usize removed_index = pos->second;
        m_entries.erase(m_entries.begin() + static_cast<::core::isize>(removed_index));
        m_by_id.erase(pos);
        for (auto& [entry_id, idx] : m_by_id) {
            (void)entry_id;
            if (idx > removed_index) {
                --idx;
            }
        }
        return true;
    }

    template <typename EnumT>
        requires std::is_enum_v<EnumT>
    bool Remove(EnumT id) {
        return Remove(static_cast<u32>(std::to_underlying(id)));
    }

    [[nodiscard]] const ProgramT* Find(u32 id) const noexcept {
        const auto pos = LowerBoundId(id);
        if (pos == m_by_id.end() || pos->first != id) {
            return nullptr;
        }
        return &m_entries[pos->second].program;
    }

    template <typename EnumT>
        requires std::is_enum_v<EnumT>
    [[nodiscard]] const ProgramT* Find(EnumT id) const noexcept {
        return Find(static_cast<u32>(std::to_underlying(id)));
    }

    [[nodiscard]] ProgramT* FindMutable(u32 id) noexcept {
        const auto pos = LowerBoundId(id);
        if (pos == m_by_id.end() || pos->first != id) {
            return nullptr;
        }
        return &m_entries[pos->second].program;
    }

    template <typename EnumT>
        requires std::is_enum_v<EnumT>
    [[nodiscard]] ProgramT* FindMutable(EnumT id) noexcept {
        return FindMutable(static_cast<u32>(std::to_underlying(id)));
    }

    [[nodiscard]] const ProgramT* FindByName(StrView name) const noexcept {
        if (name.empty()) {
            return nullptr;
        }
        for (const auto& entry : m_entries) {
            if (entry.name == name) {
                return &entry.program;
            }
        }
        return nullptr;
    }

    [[nodiscard]] ProgramT* FindMutableByName(StrView name) noexcept {
        if (name.empty()) {
            return nullptr;
        }
        for (auto& entry : m_entries) {
            if (entry.name == name) {
                return &entry.program;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool Contains(u32 id) const noexcept {
        const auto pos = LowerBoundId(id);
        return pos != m_by_id.end() && pos->first == id;
    }

    template <typename EnumT>
        requires std::is_enum_v<EnumT>
    [[nodiscard]] bool Contains(EnumT id) const noexcept {
        return Contains(static_cast<u32>(std::to_underlying(id)));
    }

    [[nodiscard]] usize Count() const noexcept { return m_entries.size(); }

    [[nodiscard]] Span<const Entry> Entries() const noexcept { return m_entries; }

    void Clear() noexcept {
        m_entries.clear();
        m_by_id.clear();
    }

private:
    [[nodiscard]] auto LowerBoundId(u32 id) const noexcept {
        return std::lower_bound(m_by_id.begin(), m_by_id.end(), id,
                                [](const std::pair<u32, usize>& entry, u32 key) noexcept { return entry.first < key; });
    }

    [[nodiscard]] auto LowerBoundId(u32 id) noexcept {
        return std::lower_bound(m_by_id.begin(), m_by_id.end(), id,
                                [](const std::pair<u32, usize>& entry, u32 key) noexcept { return entry.first < key; });
    }

    std::vector<Entry> m_entries{};
    std::vector<std::pair<u32, usize>> m_by_id{};
};

} // namespace bof3::story
