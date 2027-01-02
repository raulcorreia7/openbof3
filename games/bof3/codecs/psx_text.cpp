#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/resources.hpp>
#include <bof3/psx/text.h>
#include <content/localization/text.hpp>

#include "psx_internal.hpp"

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr core::u8 kSjisLead = 0x81u;
constexpr core::u8 kSjisUpperLead = 0x82u;
constexpr core::u8 kSjisSpaceTrail = 0x40u;
constexpr core::u8 kSjisZeroTrail = 0x4Fu;
constexpr core::u8 kSjisNineTrail = 0x58u;
constexpr core::u8 kSjisATrail = 0x60u;
constexpr core::u8 kSjisZTrail = 0x79u;
constexpr core::u8 kSjisLowerATrail = 0x81u;
constexpr core::u8 kSjisLowerZTrail = 0x9Au;
constexpr core::u32 kHexMask = 0x0Fu;
constexpr core::u32 kHexShift = 4u;
constexpr core::u32 kAsciiUpperA = 'A';
constexpr core::u32 kAsciiLowerA = 'a';
constexpr core::u32 kAsciiDigit0 = '0';
constexpr core::u32 kAsciiPrintableMin = 0x20u;
constexpr core::u32 kAsciiPrintableMax = 0x7Eu;
constexpr core::u32 kHexAlphaBase = 10u;
constexpr char32_t kUtf8Max1Byte = 0x7Fu;
constexpr char32_t kUtf8Max2Byte = 0x7FFu;
constexpr char32_t kUtf8Max3Byte = 0xFFFFu;
constexpr core::u32 kUtf8Lead2 = 0xC0u;
constexpr core::u32 kUtf8Lead2Mask = 0xE0u;
constexpr core::u32 kUtf8Lead2Payload = 0x1Fu;
constexpr core::u32 kUtf8Lead3 = 0xE0u;
constexpr core::u32 kUtf8Lead3Mask = 0xF0u;
constexpr core::u32 kUtf8Lead3Payload = 0x0Fu;
constexpr core::u32 kUtf8Cont = 0x80u;
constexpr core::u32 kUtf8ContMask = 0x3Fu;
constexpr core::u32 kUtf8Shift1 = 6u;
constexpr core::u32 kUtf8Shift2 = 12u;
constexpr core::usize kUtf8Len3 = 3u;
constexpr core::usize kOpPrefixLen = 3u;
constexpr core::usize kOpTagMinLen = 5u;
constexpr core::usize kOpTagOperandLen = 8u;
constexpr core::usize kOpTagColonIdx = 5u;
constexpr core::usize kOpTagOperandIdx = 6u;
constexpr core::usize kRawPrefixLen = 4u;
constexpr core::usize kRawTagLen = 6u;

constexpr std::array<char, 16u> kHexDigits{
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F',
};

void AppendUtf8(core::Str& out, char32_t cp) {
    if (cp <= kUtf8Max1Byte) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= kUtf8Max2Byte) {
        out.push_back(static_cast<char>(kUtf8Lead2 | (cp >> kUtf8Shift1)));
        out.push_back(static_cast<char>(kUtf8Cont | (cp & kUtf8ContMask)));
    } else if (cp <= kUtf8Max3Byte) {
        out.push_back(static_cast<char>(kUtf8Lead3 | (cp >> kUtf8Shift2)));
        out.push_back(static_cast<char>(kUtf8Cont | ((cp >> kUtf8Shift1) & kUtf8ContMask)));
        out.push_back(static_cast<char>(kUtf8Cont | (cp & kUtf8ContMask)));
    }
}

[[nodiscard]] bool DecodeNextUtf8(core::StrView in, core::usize& pos, char32_t& out) noexcept {
    if (pos >= in.size()) return false;
    const auto b0 = static_cast<core::u8>(in[pos]);
    if (b0 < kUtf8Cont) {
        out = b0;
        ++pos;
        return true;
    }
    if ((b0 & kUtf8Lead2Mask) == kUtf8Lead2 && pos + 1u < in.size()) {
        out = ((b0 & kUtf8Lead2Payload) << kUtf8Shift1) | (static_cast<core::u8>(in[pos + 1u]) & kUtf8ContMask);
        pos += 2u;
        return true;
    }
    if ((b0 & kUtf8Lead3Mask) == kUtf8Lead3 && pos + 2u < in.size()) {
        out = ((b0 & kUtf8Lead3Payload) << kUtf8Shift2) |
              ((static_cast<core::u8>(in[pos + 1u]) & kUtf8ContMask) << kUtf8Shift1) |
              (static_cast<core::u8>(in[pos + 2u]) & kUtf8ContMask);
        pos += kUtf8Len3;
        return true;
    }
    return false;
}

[[nodiscard]] core::i32 HexValue(char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return static_cast<core::i32>(kHexAlphaBase) + (c - 'A');
    if (c >= 'a' && c <= 'f') return static_cast<core::i32>(kHexAlphaBase) + (c - 'a');
    return -1;
}

void AppendHexByte(core::Str& out, core::u8 b) {
    const core::u32 u = b;
    out.push_back(kHexDigits[(u >> kHexShift) & kHexMask]);
    out.push_back(kHexDigits[u & kHexMask]);
}

[[nodiscard]] core::Str DecodeSaveTitle(core::ByteSpan raw) {
    core::Str out;
    for (core::usize i = 0u; i < raw.size(); ++i) {
        const auto b = std::to_integer<core::u8>(raw[i]);
        if (b == 0u) break;
        if (b == kSjisLead && i + 1u < raw.size()) {
            const auto t = std::to_integer<core::u8>(raw[++i]);
            out.push_back(t == kSjisSpaceTrail ? ' ' : '?');
        } else if (b == kSjisUpperLead && i + 1u < raw.size()) {
            const auto t = std::to_integer<core::u8>(raw[++i]);
            if (t >= kSjisZeroTrail && t <= kSjisNineTrail) {
                out.push_back(static_cast<char>(kAsciiDigit0 + (t - kSjisZeroTrail)));
            } else if (t >= kSjisATrail && t <= kSjisZTrail) {
                out.push_back(static_cast<char>(kAsciiUpperA + (t - kSjisATrail)));
            } else if (t >= kSjisLowerATrail && t <= kSjisLowerZTrail) {
                out.push_back(static_cast<char>(kAsciiLowerA + (t - kSjisLowerATrail)));
            } else {
                out.push_back('?');
            }
        } else if (b >= kAsciiPrintableMin && b <= kAsciiPrintableMax) {
            out.push_back(static_cast<char>(b));
        }
    }
    return out;
}

[[nodiscard]] std::vector<core::byte> EncodeSaveTitle(core::StrView utf8) {
    std::vector<core::byte> out;
    out.reserve(utf8.size() * 2u);
    for (const char ch : utf8) {
        if (ch == ' ') {
            out.push_back(std::byte{kSjisLead});
            out.push_back(std::byte{kSjisSpaceTrail});
        } else if (ch >= '0' && ch <= '9') {
            out.push_back(std::byte{kSjisUpperLead});
            out.push_back(std::byte{static_cast<core::u8>(kSjisZeroTrail + (ch - '0'))});
        } else if (ch >= 'A' && ch <= 'Z') {
            out.push_back(std::byte{kSjisUpperLead});
            out.push_back(std::byte{static_cast<core::u8>(kSjisATrail + (ch - 'A'))});
        } else if (ch >= 'a' && ch <= 'z') {
            out.push_back(std::byte{kSjisUpperLead});
            out.push_back(std::byte{static_cast<core::u8>(kSjisLowerATrail + (ch - 'a'))});
        } else {
            out.push_back(std::byte{static_cast<core::u8>(ch)});
        }
    }
    return out;
}

[[nodiscard]] sdk::l10n::TextEncoding ToL10nEncoding(bof3_text_encoding_t enc) noexcept {
    return enc == BOF3_TEXT_ENCODING_NAME ? sdk::l10n::TextEncoding::Name : sdk::l10n::TextEncoding::Message;
}

[[nodiscard]] core::Str DecodeTokensToUtf8(const sdk::l10n::GameText& decoded, bool preserve_opcodes) {
    core::Str out;
    for (const auto& token : decoded.tokens) {
        if (const auto* cp = std::get_if<char32_t>(&token)) {
            AppendUtf8(out, *cp);
        } else if (const auto* op = std::get_if<sdk::l10n::TextControl>(&token)) {
            if (op->code == sdk::l10n::TextCode::Newline) {
                out.push_back('\n');
            } else if (preserve_opcodes) {
                out.append("{op:");
                AppendHexByte(out, static_cast<core::u8>(op->code));
                if (op->operand) {
                    out.push_back(':');
                    AppendHexByte(out, std::to_integer<core::u8>(*op->operand));
                }
                out.push_back('}');
            }
        } else if (const auto* raw = std::get_if<std::byte>(&token); preserve_opcodes && raw != nullptr) {
            out.append("{raw:");
            AppendHexByte(out, std::to_integer<core::u8>(*raw));
            out.push_back('}');
        }
    }
    return out;
}

[[nodiscard]] bool ParseHexByte(core::StrView s, core::u8& out) noexcept {
    if (s.size() != 2u) return false;
    const core::i32 hi = HexValue(s[0]);
    const core::i32 lo = HexValue(s[1]);
    if (hi < 0 || lo < 0) return false;
    out = static_cast<core::u8>((static_cast<core::u32>(hi) << kHexShift) | static_cast<core::u32>(lo));
    return true;
}

[[nodiscard]] bof3_status_t EncodeUtf8ToTokens(sdk::l10n::TextEncoding enc, core::StrView utf8,
                                               std::vector<core::byte>& out_raw) {
    std::vector<sdk::l10n::TextToken> tokens;
    core::usize pos = 0u;
    while (pos < utf8.size()) {
        if (utf8[pos] == '\n') {
            tokens.emplace_back(sdk::l10n::TextControl{sdk::l10n::TextCode::Newline, std::nullopt});
            ++pos;
            continue;
        }
        if (utf8[pos] == '{') {
            const core::usize close = utf8.find('}', pos);
            if (close == core::StrView::npos) return BOF3_STATUS_INVALID_ARGUMENT;
            const core::StrView tag = utf8.substr(pos + 1u, close - pos - 1u);
            if (tag.size() >= kOpTagMinLen && tag.starts_with("op:")) {
                core::u8 code = 0u;
                if (!ParseHexByte(tag.substr(kOpPrefixLen, 2u), code)) return BOF3_STATUS_INVALID_ARGUMENT;
                std::optional<std::byte> operand;
                if (tag.size() == kOpTagOperandLen && tag[kOpTagColonIdx] == ':') {
                    core::u8 op_val = 0u;
                    if (!ParseHexByte(tag.substr(kOpTagOperandIdx, 2u), op_val)) return BOF3_STATUS_INVALID_ARGUMENT;
                    operand = std::byte{op_val};
                }
                tokens.emplace_back(sdk::l10n::TextControl{static_cast<sdk::l10n::TextCode>(code), operand});
                pos = close + 1u;
                continue;
            }
            if (tag.size() == kRawTagLen && tag.starts_with("raw:")) {
                core::u8 raw_b = 0u;
                if (!ParseHexByte(tag.substr(kRawPrefixLen, 2u), raw_b)) return BOF3_STATUS_INVALID_ARGUMENT;
                tokens.emplace_back(std::byte{raw_b});
                pos = close + 1u;
                continue;
            }
            return BOF3_STATUS_INVALID_ARGUMENT;
        }
        char32_t cp = 0;
        if (!DecodeNextUtf8(utf8, pos, cp)) return BOF3_STATUS_INVALID_ARGUMENT;
        tokens.emplace_back(cp);
    }
    out_raw = sdk::l10n::EncodeText({enc, std::move(tokens)});
    return BOF3_STATUS_OK;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_text_decode_utf8(const bof3_text_options_t* options, bof3_bytes_view_t raw_bytes,
                                                  bof3_mut_bytes_view_t out_utf8, core::usize* out_required) {
    if (options == nullptr || out_required == nullptr || !psx_codecs::HeaderOk(&options->header, sizeof(*options)) ||
        !psx_codecs::ValidView(raw_bytes) || !psx_codecs::ValidMutView(out_utf8)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (options->encoding < BOF3_TEXT_ENCODING_MESSAGE || options->encoding > BOF3_TEXT_ENCODING_SAVE_TITLE) {
        return BOF3_STATUS_UNSUPPORTED;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan raw = psx_codecs::ToByteSpan(raw_bytes);
        const bool preserve = (options->flags & BOF3_TEXT_FLAG_PRESERVE_RAW_OPCODES) != 0u;
        core::Str text;
        if (options->encoding == BOF3_TEXT_ENCODING_SAVE_TITLE) {
            text = DecodeSaveTitle(raw);
        } else {
            const auto decoded = sdk::l10n::DecodeText(ToL10nEncoding(options->encoding), raw);
            text = DecodeTokensToUtf8(decoded, preserve);
        }
        return psx_codecs::CopySized(core::ByteSpan{reinterpret_cast<const core::byte*>(text.data()), text.size()},
                                     out_utf8, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_text_encode_bytes(const bof3_text_options_t* options, bof3_str_view_t utf8_text,
                                                   bof3_mut_bytes_view_t out_raw, core::usize* out_required) {
    if (options == nullptr || out_required == nullptr || !psx_codecs::HeaderOk(&options->header, sizeof(*options)) ||
        !psx_codecs::ValidStrView(utf8_text) || !psx_codecs::ValidMutView(out_raw)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (options->encoding < BOF3_TEXT_ENCODING_MESSAGE || options->encoding > BOF3_TEXT_ENCODING_SAVE_TITLE) {
        return BOF3_STATUS_UNSUPPORTED;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::StrView text = psx_codecs::ToStrView(utf8_text);
        std::vector<core::byte> raw;
        if (options->encoding == BOF3_TEXT_ENCODING_SAVE_TITLE) {
            raw = EncodeSaveTitle(text);
        } else {
            if (const bof3_status_t st = EncodeUtf8ToTokens(ToL10nEncoding(options->encoding), text, raw);
                st != BOF3_STATUS_OK) {
                return st;
            }
        }
        return psx_codecs::CopySized(core::ByteSpan{raw}, out_raw, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_text_table_inspect(bof3_bytes_view_t table_bytes, bof3_text_encoding_t encoding,
                                                    bof3_text_table_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(table_bytes) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan bytes = psx_codecs::ToByteSpan(table_bytes);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        if (encoding == BOF3_TEXT_ENCODING_RESOURCE) {
            const auto res = bof3::assets::formats::ParseResources(bytes);
            out_info->section_count = 2u;
            out_info->entry_count = static_cast<core::u32>(res.first.slots.size() + res.second.slots.size());
        } else {
            const auto msg = bof3::assets::formats::ParseMessages(bytes);
            out_info->section_count = 1u;
            out_info->entry_count = static_cast<core::u32>(msg.slots.size());
        }
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_text_table_read_entry(bof3_bytes_view_t table_bytes, bof3_text_encoding_t encoding,
                                                       core::u32 index, bof3_mut_bytes_view_t out_raw,
                                                       core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(table_bytes) || !psx_codecs::ValidMutView(out_raw)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan bytes = psx_codecs::ToByteSpan(table_bytes);
        if (encoding == BOF3_TEXT_ENCODING_RESOURCE) {
            const auto res = bof3::assets::formats::ParseResources(bytes);
            const core::usize first_n = res.first.slots.size();
            const auto& tbl = index < first_n ? res.first : res.second;
            const core::usize local = index < first_n ? index : (index - first_n);
            if (local >= tbl.slots.size()) return BOF3_STATUS_NOT_FOUND;
            if (!tbl.slots[local]) return psx_codecs::CopySized({}, out_raw, out_required);
            return psx_codecs::CopySized(core::ByteSpan{tbl.messages[*tbl.slots[local]]}, out_raw, out_required);
        }
        const auto msg = bof3::assets::formats::ParseMessages(bytes);
        if (index >= msg.slots.size()) return BOF3_STATUS_NOT_FOUND;
        if (!msg.slots[index]) return psx_codecs::CopySized({}, out_raw, out_required);
        return psx_codecs::CopySized(core::ByteSpan{msg.messages[*msg.slots[index]]}, out_raw, out_required);
    });
}

} // extern "C"
