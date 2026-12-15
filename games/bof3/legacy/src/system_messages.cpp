#include <content/retail/addresses.hpp>
#include <content/retail/resources.hpp>

#include "catalog.hpp"

namespace bof3::legacy {
namespace {

// Keep unsupported inserts and interactive prompts unavailable as plain dialogue.
Str system_message(usize slot, ByteSpan bytes) {
    using namespace content::localization;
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

void load_system_messages(const DiscCueReader& disc, GameContent& content) {
    // GAME + 0xc038 tests bit 13 and +0xc05c indexes the first bank with the low 12 bits.
    const auto first = read_archive(disc, "bin/etc/first.emi");
    const auto resources = content::retail::parse_resources(entry(first, content::retail::usa_addresses.resources));
    const auto& table = resources.first;
    std::vector<Str> messages(table.slots.size());
    for (usize i = 0; i < table.slots.size(); ++i) {
        if (table.slots[i]) messages[i] = system_message(i, table.messages.at(*table.slots[i]));
    }
    content.system_messages = std::move(messages);
}

} // namespace bof3::legacy
