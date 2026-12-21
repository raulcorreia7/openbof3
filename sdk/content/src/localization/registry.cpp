#include <content/localization/font.hpp>
#include <content/localization/registry.hpp>
#include <content/localization/text.hpp>

namespace content::localization {
namespace {

template <TextEncoding mode> auto field(std::string_view id) {
    return retail::codec<[](retail::Input input) { return decode_text(mode, input.bytes); },
                         [](const GameText& text) {
                             if (text.encoding != mode) throw std::invalid_argument("wrong field encoding");
                             return encode_text(text);
                         }>(id, "text", [](retail::Input) { return false; });
}

} // namespace

std::span<const retail::Format> formats() {
    static const auto catalog = [] {
        auto base = retail::formats();
        std::vector<retail::Format> result(base.begin(), base.end());
        result.push_back(field<TextEncoding::name>("name"));
        result.push_back(field<TextEncoding::message>("message"));
        result.push_back(retail::codec<[](retail::Input i) { return parse_font(i.bytes); }, encode_font>(
            "font", "font", [](retail::Input i) { return i.type == 3 && i.address == FontSheet::upload; }));
        return result;
    }();
    return catalog;
}

} // namespace content::localization
