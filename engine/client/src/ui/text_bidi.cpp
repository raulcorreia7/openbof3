#include "text_bidi.hpp"

#include <algorithm>
#if defined(ENGINE_HAS_SDL3)
  #include <SDL3/SDL_stdinc.h>
#endif

namespace client::detail {

namespace {

#if !defined(ENGINE_HAS_SDL3)
[[nodiscard]] DecodedCodepoint decode_utf8_at(StrView text, usize i) noexcept {
    const auto b0 = static_cast<u8>(text[i]);
    const auto is_cont = [&](usize idx) noexcept {
        return idx < text.size() && (static_cast<u8>(text[idx]) & 0xC0u) == 0x80u;
    };
    const auto cont_bits = [&](usize idx) noexcept { return static_cast<u32>(static_cast<u8>(text[idx]) & 0x3Fu); };
    if (b0 < 0x80u) return DecodedCodepoint{b0, i, 1u};
    if ((b0 & 0xE0u) == 0xC0u && is_cont(i + 1u)) {
        return DecodedCodepoint{(static_cast<u32>(b0 & 0x1Fu) << 6u) | cont_bits(i + 1u), i, 2u};
    }
    if ((b0 & 0xF0u) == 0xE0u && is_cont(i + 1u) && is_cont(i + 2u)) {
        const u32 cp = (static_cast<u32>(b0 & 0x0Fu) << 12u) | (cont_bits(i + 1u) << 6u) | cont_bits(i + 2u);
        return DecodedCodepoint{cp, i, 3u};
    }
    if ((b0 & 0xF8u) == 0xF0u && is_cont(i + 1u) && is_cont(i + 2u) && is_cont(i + 3u)) {
        const u32 cp = (static_cast<u32>(b0 & 0x07u) << 18u) | (cont_bits(i + 1u) << 12u) | (cont_bits(i + 2u) << 6u) |
                       cont_bits(i + 3u);
        return DecodedCodepoint{cp, i, 4u};
    }
    return DecodedCodepoint{0xFFFDu, i, 1u};
}
#endif

// Covers Hebrew and Arabic Unicode blocks that mandate RTL shaping.
[[nodiscard]] constexpr bool is_strong_rtl_codepoint(u32 cp) noexcept {
    return (cp >= 0x0590u && cp <= 0x05FFu) || (cp >= 0x0600u && cp <= 0x06FFu) || (cp >= 0x0750u && cp <= 0x077Fu) ||
           (cp >= 0x08A0u && cp <= 0x08FFu) || (cp >= 0xFB50u && cp <= 0xFDFFu) || (cp >= 0xFE70u && cp <= 0xFEFFu);
}

[[nodiscard]] constexpr bool is_neutral_codepoint(u32 cp) noexcept {
    return cp <= 0x2Fu || (cp >= 0x3Au && cp <= 0x40u) || (cp >= 0x5Bu && cp <= 0x60u) ||
           (cp >= 0x7Bu && cp <= 0x7Fu) || cp == 0x00A0u || (cp >= 0x0300u && cp <= 0x036Fu) ||
           (cp >= 0x2000u && cp <= 0x206Fu);
}

} // namespace

std::vector<DecodedCodepoint> decode_utf8(StrView text) {
    std::vector<DecodedCodepoint> out;
    out.reserve(text.size());
#if defined(ENGINE_HAS_SDL3)
    const char* cursor = text.data();
    const char* const base = cursor;
    usize remaining = text.size();
    while (remaining > 0u) {
        const char* prev = cursor;
        const u32 cp = static_cast<u32>(SDL_StepUTF8(&cursor, &remaining));
        // SDL_StepUTF8 does not advance past an embedded NUL byte.
        if (cp == 0u && cursor == prev) {
            ++cursor;
            --remaining;
        }
        out.push_back(DecodedCodepoint{cp, static_cast<usize>(prev - base), static_cast<usize>(cursor - prev)});
    }
#else
    for (usize i = 0; i < text.size();) {
        const DecodedCodepoint decoded = decode_utf8_at(text, i);
        out.push_back(decoded);
        i += decoded.length;
    }
#endif
    return out;
}

DirClass classify_codepoint(u32 cp) noexcept {
    if (is_strong_rtl_codepoint(cp)) return DirClass::Rtl;
    if (cp >= '0' && cp <= '9') return DirClass::Digit;
    if (is_neutral_codepoint(cp)) return DirClass::Neutral;
    return DirClass::Ltr;
}

BidiSummary analyze_bidi(const std::vector<DecodedCodepoint>& cps) noexcept {
    BidiSummary summary{};
    bool has_first_strong = false;
    for (const DecodedCodepoint& d : cps) {
        const DirClass dc = classify_codepoint(d.cp);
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

Opt<usize> find_prev_resolved(const std::vector<u8>& resolved, usize idx) noexcept {
    for (usize p = idx; p > 0u; --p) {
        if (resolved[p - 1u] != 0u) return p - 1u;
    }
    return std::nullopt;
}

Opt<usize> find_next_resolved(const std::vector<u8>& resolved, usize idx) noexcept {
    for (usize j = idx + 1u; j < resolved.size(); ++j) {
        if (resolved[j] != 0u) return j;
    }
    return std::nullopt;
}

void resolve_neutral_direction(const std::vector<u8>& cp_rtl, Opt<usize> prev_idx, Opt<usize> next_idx, u8 base_dir,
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

std::vector<ScriptRun> build_script_runs(const std::vector<DecodedCodepoint>& cps, const std::vector<u32>& cp_font,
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
