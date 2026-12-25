#include <bof3/assets/formats/font.hpp>
#include <bof3/assets/formats/localization_registry.hpp>
#include <content/localization/text.hpp>

namespace bof3::assets::formats {
namespace {

constexpr u32 kVramUploadEntryType = 3u;

template <openbof::l10n::TextEncoding mode> auto Field(std::string_view id) {
    return Codec<[](Input input) { return openbof::l10n::DecodeText(mode, input.bytes); },
                 [](const openbof::l10n::GameText& text) {
                     if (text.encoding != mode) throw std::invalid_argument("wrong field encoding");
                     return openbof::l10n::EncodeText(text);
                 }>(id, "text", [](Input) { return false; });
}

} // namespace

std::span<const Format> LocalizationFormats() {
    static const auto catalog = [] {
        auto base = bof3::assets::formats::Formats();
        std::vector<Format> result(base.begin(), base.end());
        result.push_back(Field<openbof::l10n::TextEncoding::Name>("name"));
        result.push_back(Field<openbof::l10n::TextEncoding::Message>("message"));
        result.push_back(Codec<[](Input i) { return ParseFont(i.bytes); }, EncodeFont>(
            "font", "font", [](Input i) { return i.type == kVramUploadEntryType && i.address == FontSheet::kUpload; }));
        return result;
    }();
    return catalog;
}

} // namespace bof3::assets::formats
