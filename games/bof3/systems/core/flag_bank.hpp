#pragma once

// Unified scenario flag bitbank backed by core::DynamicBitset and script variable store.

#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace bof3::core {

using ::core::i32;
using ::core::Span;
using ::core::u32;
using ::core::u64;
using ::core::usize;

class Flags {
public:
    static constexpr u32 kWordShift = 6u;
    static constexpr u32 kBitMask = 63u;

    [[nodiscard]] bool Test(u32 bit) const noexcept;
    void Set(u32 bit);
    void Clear(u32 bit) noexcept;
    void SetValue(u32 bit, bool on);
    void ClearAll() noexcept;

    [[nodiscard]] i32 Var(usize index) const noexcept;
    void SetVar(usize index, i32 value);
    i32 IncVar(usize index, i32 delta = 1);

    [[nodiscard]] Span<const u64> Words() const noexcept { return m_words; }
    [[nodiscard]] Span<const i32> Vars() const noexcept { return m_vars; }
    [[nodiscard]] const ::core::DynamicBitset& Bits() const noexcept { return m_bits; }
    void LoadWords(Span<const u64> words);
    void LoadVars(Span<const i32> vars);

    [[nodiscard]] bool operator==(const Flags& rhs) const noexcept {
        return m_words == rhs.m_words && m_vars == rhs.m_vars;
    }

private:
    ::core::DynamicBitset m_bits{};
    std::vector<u64> m_words{};
    std::vector<i32> m_vars{};
};

using FlagBank = Flags;

} // namespace bof3::core
