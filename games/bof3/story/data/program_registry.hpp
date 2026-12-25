#pragma once

// [bof3:story.registry] Source: SLUS_004.22 (emi/ :: ProgramRegistry)
#include <bof3/assets/schema/types.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <utility>
#include <vector>

namespace bof3::story {

using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::usize;
// Deterministic, dense-map registry for ported retail overlay programs (plchar, scenario, area, battle, boss, bmagic).
template <typename ProgramT> class ProgramRegistry {
public:
    struct Entry {
        u32 id = 0u;
        Str name{};
        ProgramT program{};
    };

    bool Register(u32 id, StrView name, ProgramT program) {
        if (m_by_id.contains(id)) {
            return false;
        }
        const usize index = m_entries.size();
        m_entries.push_back(Entry{.id = id, .name = Str{name}, .program = std::move(program)});
        m_by_id.emplace(id, index);
        if (!name.empty()) {
            m_by_name.emplace(m_entries.back().name, index);
        }
        return true;
    }

    [[nodiscard]] const ProgramT* Find(u32 id) const noexcept {
        const auto it = m_by_id.find(id);
        if (it == m_by_id.end()) {
            return nullptr;
        }
        return &m_entries[it->second].program;
    }

    [[nodiscard]] const ProgramT* FindByName(StrView name) const noexcept {
        const auto it = m_by_name.find(name);
        if (it == m_by_name.end()) {
            return nullptr;
        }
        return &m_entries[it->second].program;
    }

    [[nodiscard]] bool Contains(u32 id) const noexcept { return m_by_id.contains(id); }

    [[nodiscard]] usize Count() const noexcept { return m_entries.size(); }

    [[nodiscard]] Span<const Entry> Entries() const noexcept { return m_entries; }

    void Clear() noexcept {
        m_entries.clear();
        m_by_id.clear();
        m_by_name.clear();
    }

private:
    struct StringHash {
        using is_transparent = void;
        [[nodiscard]] usize operator()(StrView sv) const noexcept {
            return ankerl::unordered_dense::hash<StrView>{}(sv);
        }
    };

    std::vector<Entry> m_entries{};
    ankerl::unordered_dense::map<u32, usize> m_by_id{};
    ankerl::unordered_dense::map<Str, usize, StringHash, std::equal_to<>> m_by_name{};
};

} // namespace bof3::story
