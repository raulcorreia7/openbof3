#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/messages.hpp>
#include <bof3/content/retail/resources.hpp>

#include "catalog.hpp"

#include <array>
#include <variant>

namespace bof3::importer {
namespace {

struct DecodedFieldMessage {
    Str text;
    std::vector<Str> choices;
};

void append_field_control(Str& text, const openbof::l10n::TextControl& op) {
    using openbof::l10n::TextCode;
    // Character indices in the seven USA STATUS records.
    static constexpr auto names =
        std::to_array<StrView>({"{hero_name}", "Nina", "Garr", "Teepo", "Rei", "Momo", "Peco"});
    switch (op.code) {
    case TextCode::newline:
        text += '\n';
        break;
    case TextCode::page:
        text += '\f';
        break;
    case TextCode::insert: {
        const auto id = std::to_integer<usize>(op.operand.value());
        if (id < names.size()) text += names[id];
        break;
    }
    case TextCode::variable:
        text += "…";
        break;
    default:
        break;
    }
}

void append_field_glyph(Str& current, char32_t ch) {
    if (ch == U'：') {
        current += ':';
    } else if (ch == U'，') {
        current += ',';
    } else if (ch < 128) {
        current += static_cast<char>(ch);
    }
}

bool apply_field_message_control(DecodedFieldMessage& result, Str& current, bool& selecting, usize& remaining,
                                 const openbof::l10n::TextControl& op) {
    using openbof::l10n::TextCode;
    if (op.code == TextCode::choice) {
        result.text = std::move(current);
        current.clear();
        selecting = true;
        return true;
    }
    if (selecting && op.code == TextCode::box) {
        remaining = std::to_integer<usize>(op.operand.value()) & 0xfu;
        return true;
    }
    if (op.code == TextCode::end || op.code == TextCode::box_end) {
        if (!selecting) return false;
        if (!current.empty()) result.choices.push_back(std::move(current));
        current.clear();
        if (remaining <= 1) return false;
        --remaining;
        return true;
    }
    append_field_control(current, op);
    return true;
}

DecodedFieldMessage decode_field_message(ByteSpan bytes) {
    using namespace openbof::l10n;
    const auto decoded = decode_text(TextEncoding::message, bytes);
    DecodedFieldMessage result;
    bool selecting = false;
    usize remaining = 0;
    Str current;
    for (const auto& token : decoded.tokens) {
        if (const auto* ch = std::get_if<char32_t>(&token)) {
            append_field_glyph(current, *ch);
        } else if (const auto* op = std::get_if<TextControl>(&token)) {
            if (!apply_field_message_control(result, current, selecting, remaining, *op)) break;
        }
    }
    if (!selecting) result.text = std::move(current);
    return result;
}

// Keep unsupported inserts and interactive prompts unavailable as plain dialogue.
Str system_message(usize slot, ByteSpan bytes) {
    using namespace openbof::l10n;
    Str text;
    const auto decoded = decode_text(TextEncoding::message, bytes);
    for (const auto& token : decoded.tokens) {
        if (const auto* glyph = std::get_if<char32_t>(&token)) {
            if (*glyph == U'：')
                text += ':';
            else if (*glyph < 128)
                text += static_cast<char>(*glyph);
            else
                return {};
            continue;
        }
        const auto* op = std::get_if<TextControl>(&token);
        if (!op) return {};
        switch (op->code) {
        case TextCode::end:
            return text;
        case TextCode::newline:
            text += '\n';
            break;
        case TextCode::color:
        case TextCode::no_color:
            break;
        case TextCode::insert:
            if (op->operand != byte{0}) return {};
            text += "{hero_name}";
            break;
        case TextCode::variable:
            // GAME + 0x12c44 copies the gene name from bank two, slot 370 + gene ID.
            if (slot != 0xfa || op->operand != byte{0}) return {};
            text += "{gene}";
            break;
        default:
            return {};
        }
    }
    return {};
}

} // namespace

void load_system_messages(const CatalogSource& disc, GameContent& content) {
    // GAME + 0xc038 tests bit 13 and +0xc05c indexes the first bank with the low 12 bits.
    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto resources = bof3::retail::parse_resources(entry(first, bof3::retail::usa_addresses.resources));
    const auto& table = resources.first;
    std::vector<Str> messages(table.slots.size());
    for (usize i = 0; i < table.slots.size(); ++i) {
        if (table.slots[i]) messages[i] = system_message(i, table.messages.at(*table.slots[i]));
    }
    content.system_messages = std::move(messages);
}

std::vector<Str> decode_field_messages(const bof3::retail::EmiArchive& archive,
                                       std::vector<std::vector<Str>>* choices) {
    const auto table = bof3::retail::parse_messages(entry(archive, bof3::retail::usa_addresses.messages));
    std::vector<DecodedFieldMessage> decoded;
    decoded.reserve(table.messages.size());
    for (const auto& bytes : table.messages) decoded.push_back(decode_field_message(bytes));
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

} // namespace bof3::importer
