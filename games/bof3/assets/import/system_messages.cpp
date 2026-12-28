#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/messages.hpp>
#include <bof3/assets/formats/resources.hpp>

#include "catalog.hpp"

#include <array>
#include <variant>

namespace bof3::assets::import {
namespace {

struct DecodedFieldMessage {
    Str text;
    std::vector<Str> choices;
};

constexpr char32_t kAsciiLimit = 128;
constexpr usize kChoiceCountMask = 0xfu;
constexpr usize kGeneMessageSlot = 0xfau;
constexpr u8 kVariableNumberId = 1u;
constexpr u8 kVariableZennyId = 2u;

StrView VariablePlaceholder(usize slot, u8 id, bool allow_gene) noexcept {
    if (allow_gene && slot == kGeneMessageSlot && id == 0u) return "{gene}";
    if (id == kVariableNumberId) return "{number}";
    if (id == kVariableZennyId) return "{zenny}";
    return "{item}";
}

void AppendFieldControl(Str& text, const sdk::l10n::TextControl& op) {
    using sdk::l10n::TextCode;
    // Character indices in the seven USA STATUS records.
    static constexpr auto kNames =
        std::to_array<StrView>({"{hero_name}", "Nina", "Garr", "Teepo", "Rei", "Momo", "Peco"});
    switch (op.code) {
    case TextCode::Newline:
        text += '\n';
        break;
    case TextCode::Page:
        text += '\f';
        break;
    case TextCode::Insert: {
        const auto id = std::to_integer<usize>(op.operand.value_or(byte{0}));
        text += id < kNames.size() ? kNames[id] : StrView{"{target}"};
        break;
    }
    case TextCode::Variable: {
        const u8 id = std::to_integer<u8>(op.operand.value_or(byte{0}));
        text += VariablePlaceholder(0u, id, false);
        break;
    }
    case TextCode::Number:
        text += "{number}";
        break;
    default:
        break;
    }
}

void AppendFieldGlyph(Str& current, char32_t ch) {
    if (ch == U'：') {
        current += ':';
    } else if (ch == U'，') {
        current += ',';
    } else if (ch < kAsciiLimit) {
        current += static_cast<char>(ch);
    }
}

bool ApplyFieldMessageControl(DecodedFieldMessage& result, Str& current, bool& selecting, usize& remaining,
                              const sdk::l10n::TextControl& op) {
    using sdk::l10n::TextCode;
    if (op.code == TextCode::Choice) {
        result.text = std::move(current);
        current.clear();
        selecting = true;
        return true;
    }
    if (selecting && op.code == TextCode::Box) {
        if (!op.operand.has_value()) return false;
        remaining = std::to_integer<usize>(*op.operand) & kChoiceCountMask;
        return true;
    }
    if (op.code == TextCode::End || op.code == TextCode::BoxEnd) {
        if (!selecting) return false;
        if (!current.empty()) result.choices.push_back(std::move(current));
        current.clear();
        if (remaining <= 1) return false;
        --remaining;
        return true;
    }
    AppendFieldControl(current, op);
    return true;
}

DecodedFieldMessage DecodeFieldMessage(ByteSpan bytes) {
    using namespace sdk::l10n;
    const auto decoded = DecodeText(TextEncoding::Message, bytes);
    DecodedFieldMessage result;
    bool selecting = false;
    usize remaining = 0;
    Str current;
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            AppendFieldGlyph(current, *ch);
        } else if (const auto* op = std::get_if<TextControl>(&token)) {
            if (!ApplyFieldMessageControl(result, current, selecting, remaining, *op)) break;
        }
    }
    if (!selecting) result.text = std::move(current);
    return result;
}

// Keep unsupported inserts and interactive prompts unavailable as plain dialogue.
Str SystemMessage(usize slot, ByteSpan bytes) {
    using namespace sdk::l10n;
    Str text;
    const auto decoded = DecodeText(TextEncoding::Message, bytes);
    for (const auto& token : decoded.tokens) {
        if (const auto* glyph = std::get_if<char32_t>(&token)) {
            if (*glyph == U'：')
                text += ':';
            else if (*glyph < kAsciiLimit)
                text += static_cast<char>(*glyph);
            else
                return {};
            continue;
        }
        const auto* op = std::get_if<TextControl>(&token);
        if (!op) return {};
        switch (op->code) {
        case TextCode::End:
            return text;
        case TextCode::Newline:
            text += '\n';
            break;
        case TextCode::Color:
        case TextCode::NoColor:
            break;
        case TextCode::Insert: {
            const u8 id = std::to_integer<u8>(op->operand.value_or(byte{0}));
            text += id == 0u ? "{hero_name}" : "{target}";
            break;
        }
        case TextCode::Variable: {
            const u8 id = std::to_integer<u8>(op->operand.value_or(byte{0}));
            text += VariablePlaceholder(slot, id, true);
            break;
        }
        case TextCode::Number:
            text += "{number}";
            break;
        default:
            return {};
        }
    }
    return {};
}

} // namespace

void LoadSystemMessages(const CatalogSource& disc, GameContent& content) {
    // GAME + 0xc038 tests bit 13 and +0xc05c indexes the first bank with the low 12 bits.
    const auto first = ReadArchive(disc, "bin/etc/first.emi");
    const auto resources =
        bof3::assets::formats::ParseResources(Entry(first, bof3::assets::formats::kUsaAddresses.resources));
    const auto& table = resources.first;
    std::vector<Str> messages(table.slots.size());
    for (usize i = 0; i < table.slots.size(); ++i) {
        if (table.slots[i]) messages[i] = SystemMessage(i, table.messages.at(*table.slots[i]));
    }
    content.system_messages = std::move(messages);
}

std::vector<Str> DecodeFieldMessages(const bof3::assets::formats::EmiArchive& archive,
                                     std::vector<std::vector<Str>>* choices) {
    const auto table =
        bof3::assets::formats::ParseMessages(Entry(archive, bof3::assets::formats::kUsaAddresses.messages));
    std::vector<DecodedFieldMessage> decoded;
    decoded.reserve(table.messages.size());
    for (const auto& bytes : table.messages) decoded.push_back(DecodeFieldMessage(bytes));
    std::vector<Str> messages(table.slots.size());
    if (choices) choices->assign(table.slots.size(), {});
    for (usize i = 0; i < table.slots.size(); ++i) {
        if (!table.slots[i]) continue;
        const auto& value = decoded.at(*table.slots[i]);
        messages[i] = value.text;
        if (choices) (*choices)[i] = value.choices;
    }
    return messages;
}

} // namespace bof3::assets::import
