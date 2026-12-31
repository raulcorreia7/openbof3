#pragma once

// Shared token and scalar parsing utilities for DevBridge command dispatchers.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <charconv>

namespace bof3::bridge::dev_parse {

using ::core::f32;
using ::core::i32;
using ::core::StrView;
using ::core::u32;
using ::core::usize;

[[nodiscard]] inline StrView NextToken(StrView& rest) noexcept {
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1u);
    const usize sp = rest.find_first_of(" \t");
    const StrView tok = sp == StrView::npos ? rest : rest.substr(0u, sp);
    rest = sp == StrView::npos ? StrView{} : rest.substr(sp);
    return tok;
}

[[nodiscard]] inline ::core::Opt<u32> ParseU32(StrView tok) noexcept {
    if (tok.empty()) return {};
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

[[nodiscard]] inline ::core::Opt<i32> ParseI32(StrView tok) noexcept {
    if (tok.empty()) return {};
    i32 val = 0;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

[[nodiscard]] inline ::core::Opt<f32> ParseF32(StrView tok) noexcept {
    if (tok.empty()) return {};
    f32 val = 0.0f;
    const auto [ptr, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), val);
    if (ec != std::errc{} || ptr != tok.data() + tok.size()) return {};
    return val;
}

[[nodiscard]] inline bool ParseBool(StrView tok, bool& out) noexcept {
    if (tok == "on" || tok == "1" || tok == "true") {
        out = true;
        return true;
    }
    if (tok == "off" || tok == "0" || tok == "false") {
        out = false;
        return true;
    }
    return false;
}

} // namespace bof3::bridge::dev_parse
