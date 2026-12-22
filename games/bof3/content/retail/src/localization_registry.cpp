#include <bof3/content/retail/font.hpp>
#include <bof3/content/retail/localization_registry.hpp>
#include <content/localization/text.hpp>

namespace bof3::retail {
namespace {

template <openbof::l10n::TextEncoding mode> auto field(std::string_view id) {
    return codec<[](Input input) { return openbof::l10n::decode_text(mode, input.bytes); },
                 [](const openbof::l10n::GameText& text) {
                     if (text.encoding != mode) throw std::invalid_argument("wrong field encoding");
                     return openbof::l10n::encode_text(text);
                 }>(id, "text", [](Input) { return false; });
}

} // namespace

std::span<const Format> localization_formats() {
    static const auto catalog = [] {
        auto base = bof3::retail::formats();
        std::vector<Format> result(base.begin(), base.end());
        result.push_back(field<openbof::l10n::TextEncoding::name>("name"));
        result.push_back(field<openbof::l10n::TextEncoding::message>("message"));
        result.push_back(codec<[](Input i) { return parse_font(i.bytes); }, encode_font>(
            "font", "font", [](Input i) { return i.type == 3 && i.address == FontSheet::upload; }));
        return result;
    }();
    return catalog;
}

} // namespace bof3::retail
