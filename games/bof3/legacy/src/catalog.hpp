#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <content/localization/text.hpp>
#include <content/retail/emi.hpp>
#include <engine/sim/host_bridge.hpp>

#include <stdexcept>

namespace bof3::legacy {

template <class T, class Decode> bool load_catalog(const char* source, std::vector<T>* out, Str* error, Decode decode) {
    if (!error) return false;
    error->clear();
    if (!source || !*source || !out) {
        *error = "missing catalog source or destination";
        return false;
    }
    try {
        DiscCueReader disc;
        const auto opened = disc.open(source);
        if (!opened) throw std::runtime_error(opened.error());
        *out = decode(disc);
        return true;
    } catch (const std::exception& e) {
        *error = e.what();
        return false;
    }
}

inline content::retail::EmiArchive read_archive(const DiscCueReader& disc, StrView path) {
    const auto raw = disc.read_file(path);
    if (!raw) throw std::runtime_error(raw.error());
    return content::retail::parse_emi(*raw);
}

inline ByteSpan entry(const content::retail::EmiArchive& archive, u32 address, u16 type = 0) {
    for (const auto& file : archive.entries) {
        if (file.file_type == type && file.ram_ptr == address) return file.payload;
    }
    throw std::runtime_error("missing catalog archive entry");
}

inline Str catalog_name(ByteSpan bytes) {
    using namespace content::localization;
    const auto text = decode_text(TextEncoding::name, bytes);
    Str name;
    for (const auto& token : text.tokens) {
        const auto* control = std::get_if<TextControl>(&token);
        if (control && control->code == TextCode::end) break;
        const auto* glyph = std::get_if<char32_t>(&token);
        if (!glyph || *glyph > 127) throw std::runtime_error("invalid USA catalog name");
        name.push_back(static_cast<char>(*glyph));
    }
    return name;
}

} // namespace bof3::legacy
