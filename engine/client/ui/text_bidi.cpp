#include "text_bidi.hpp"

#include <engine/core/utf8.hpp>

#include <algorithm>

namespace client::detail {

namespace {

// Covers Hebrew and Arabic Unicode blocks that mandate RTL shaping.
constexpr u32 kHebrewStart = 0x0590u;
constexpr u32 kHebrewEnd = 0x05FFu;
constexpr u32 kArabicStart = 0x0600u;
constexpr u32 kArabicEnd = 0x06FFu;
constexpr u32 kArabicSupplementStart = 0x0750u;
constexpr u32 kArabicSupplementEnd = 0x077Fu;
constexpr u32 kArabicExtAStart = 0x08A0u;
constexpr u32 kArabicExtAEnd = 0x08FFu;
constexpr u32 kArabicPresAStart = 0xFB50u;
constexpr u32 kArabicPresAEnd = 0xFDFFu;
constexpr u32 kArabicPresBStart = 0xFE70u;
constexpr u32 kArabicPresBEnd = 0xFEFFu;
constexpr u32 kAsciiSlash = 0x2Fu;
constexpr u32 kAsciiColon = 0x3Au;
constexpr u32 kAsciiAt = 0x40u;
constexpr u32 kAsciiOpenBracket = 0x5Bu;
constexpr u32 kAsciiGrave = 0x60u;
constexpr u32 kAsciiOpenBrace = 0x7Bu;
constexpr u32 kAsciiDel = 0x7Fu;
constexpr u32 kNoBreakSpace = 0x00A0u;
constexpr u32 kCombiningStart = 0x0300u;
constexpr u32 kCombiningEnd = 0x036Fu;
constexpr u32 kGeneralPunctStart = 0x2000u;
constexpr u32 kGeneralPunctEnd = 0x206Fu;

[[nodiscard]] constexpr bool IsStrongRtlCodepoint(u32 cp) noexcept {
    return (cp >= kHebrewStart && cp <= kHebrewEnd) || (cp >= kArabicStart && cp <= kArabicEnd) ||
           (cp >= kArabicSupplementStart && cp <= kArabicSupplementEnd) ||
           (cp >= kArabicExtAStart && cp <= kArabicExtAEnd) || (cp >= kArabicPresAStart && cp <= kArabicPresAEnd) ||
           (cp >= kArabicPresBStart && cp <= kArabicPresBEnd);
}

[[nodiscard]] constexpr bool IsNeutralCodepoint(u32 cp) noexcept {
    return cp <= kAsciiSlash || (cp >= kAsciiColon && cp <= kAsciiAt) ||
           (cp >= kAsciiOpenBracket && cp <= kAsciiGrave) || (cp >= kAsciiOpenBrace && cp <= kAsciiDel) ||
           cp == kNoBreakSpace || (cp >= kCombiningStart && cp <= kCombiningEnd) ||
           (cp >= kGeneralPunctStart && cp <= kGeneralPunctEnd);
}

} // namespace

std::vector<DecodedCodepoint> DecodeUtf8(StrView text) {
    std::vector<DecodedCodepoint> out;
    out.reserve(text.size());
    for (usize i = 0; i < text.size();) {
        const usize start = i;
        const u32 cp = core::DecodeUtf8Next(text, i);
        out.push_back(DecodedCodepoint{cp, start, i - start});
    }
    return out;
}

DirClass ClassifyCodepoint(u32 cp) noexcept {
    if (IsStrongRtlCodepoint(cp)) return DirClass::Rtl;
    if (cp >= '0' && cp <= '9') return DirClass::Digit;
    if (IsNeutralCodepoint(cp)) return DirClass::Neutral;
    return DirClass::Ltr;
}

BidiSummary AnalyzeBidi(const std::vector<DecodedCodepoint>& cps) noexcept {
    BidiSummary summary{};
    bool has_first_strong = false;
    for (const DecodedCodepoint& d : cps) {
        const DirClass dc = ClassifyCodepoint(d.cp);
        if (dc == DirClass::Rtl) {
            summary.has_rtl = true;
            if (!has_first_strong) {
                has_first_strong = true;
                summary.first_strong_rtl = true;
            }
        } else if (dc == DirClass::Ltr && !has_first_strong) {
            has_first_strong = true;
            summary.first_strong_rtl = false;
        }
    }
    return summary;
}

Opt<usize> FindPrevResolved(const std::vector<u8>& resolved, usize idx) noexcept {
    for (usize p = idx; p > 0u; --p) {
        if (resolved[p - 1u] != 0u) return p - 1u;
    }
    return std::nullopt;
}

Opt<usize> FindNextResolved(const std::vector<u8>& resolved, usize idx) noexcept {
    for (usize j = idx + 1u; j < resolved.size(); ++j) {
        if (resolved[j] != 0u) return j;
    }
    return std::nullopt;
}

void ResolveNeutralDirection(const std::vector<u8>& cp_rtl, Opt<usize> prev_idx, Opt<usize> next_idx, u8 base_dir,
                             u8& resolved_dir, Opt<usize>& preferred_neighbor) noexcept {
    resolved_dir = base_dir;
    preferred_neighbor.reset();
    if (prev_idx && next_idx) {
        if (cp_rtl[*prev_idx] == cp_rtl[*next_idx]) {
            resolved_dir = cp_rtl[*prev_idx];
            preferred_neighbor = prev_idx;
        } else {
            preferred_neighbor = (resolved_dir == cp_rtl[*next_idx]) ? next_idx : prev_idx;
        }
    } else if (prev_idx) {
        resolved_dir = cp_rtl[*prev_idx];
        preferred_neighbor = prev_idx;
    } else if (next_idx) {
        resolved_dir = cp_rtl[*next_idx];
        preferred_neighbor = next_idx;
    }
}

std::vector<ScriptRun> BuildScriptRuns(const std::vector<DecodedCodepoint>& cps, const std::vector<u32>& cp_font,
                                       const std::vector<u8>& cp_rtl, bool base_rtl) {
    std::vector<ScriptRun> runs;
    for (usize i = 0; i < cps.size(); ++i) {
        const u32 font_idx = cp_font[i];
        const bool run_rtl = cp_rtl[i] != 0u;
        if (!runs.empty() && runs.back().font_index == font_idx && runs.back().rtl == run_rtl) {
            runs.back().byte_len += cps[i].length;
        } else {
            runs.push_back(ScriptRun{cps[i].offset, cps[i].length, font_idx, run_rtl});
        }
    }
    if (base_rtl && runs.size() > 1u) {
        std::ranges::reverse(runs);
    }
    return runs;
}

} // namespace client::detail
