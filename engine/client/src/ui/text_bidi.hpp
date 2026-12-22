#pragma once

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <vector>

namespace client::detail {

using core::Opt;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

struct DecodedCodepoint {
    u32 cp = 0;
    usize offset = 0;
    usize length = 1;
};

enum class DirClass : u8 {
    Neutral = 0,
    Ltr = 1,
    Rtl = 2,
    Digit = 3,
};

struct BidiSummary {
    bool has_rtl = false;
    bool first_strong_rtl = false;
};

struct ScriptRun {
    usize byte_start = 0;
    usize byte_len = 0;
    u32 font_index = 0;
    bool rtl = false;
};

[[nodiscard]] std::vector<DecodedCodepoint> DecodeUtf8(StrView text);
[[nodiscard]] DirClass ClassifyCodepoint(u32 cp) noexcept;
[[nodiscard]] BidiSummary AnalyzeBidi(const std::vector<DecodedCodepoint>& cps) noexcept;
[[nodiscard]] Opt<usize> FindPrevResolved(const std::vector<u8>& resolved, usize idx) noexcept;
[[nodiscard]] Opt<usize> FindNextResolved(const std::vector<u8>& resolved, usize idx) noexcept;
void ResolveNeutralDirection(const std::vector<u8>& cp_rtl, Opt<usize> prev_idx, Opt<usize> next_idx, u8 base_dir,
                             u8& resolved_dir, Opt<usize>& preferred_neighbor) noexcept;
[[nodiscard]] std::vector<ScriptRun> BuildScriptRuns(const std::vector<DecodedCodepoint>& cps,
                                                     const std::vector<u32>& cp_font, const std::vector<u8>& cp_rtl,
                                                     bool base_rtl);

} // namespace client::detail
