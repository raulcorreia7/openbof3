#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <engine/core/scalars.hpp>

#include <any>
#include <cstddef>
#include <functional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
// Borrowed bytes and address profile must outlive probing and decoding.
struct Input {
    std::span<const std::byte> bytes;
    u16 type = 0;
    u32 address = 0;
    std::reference_wrapper<const EntryAddresses> layout = kUsaAddresses;
};

struct Format {
    std::string_view id;
    std::string_view family;
    bool (*probe)(Input);
    std::any (*decode)(Input);
    std::vector<std::byte> (*encode)(const std::any&);
    std::string_view revision = "usa";
    u32 version = 1;

    // Probes select candidates. Full validation always traverses the actual parser.
    void Validate(Input input) const { (void)decode(input); }
};

template <auto Read, auto Write>
constexpr Format Codec(std::string_view id, std::string_view family, bool (*probe)(Input)) {
    return {id, family, probe, [](Input input) -> std::any { return Read(input); },
            [](const std::any& value) {
                auto typed = std::any_cast<decltype(Read(Input{}))>(&value);
                if (!typed) throw std::invalid_argument("wrong definition for codec");
                return Write(*typed);
            }};
}

std::span<const Format> Formats();
// Whole EMI entries only. Unknown placements return nullptr. Decode validates the candidate.
const Format* ClassifyEntry(Input input);
const Format& FindFormat(std::string_view id, std::string_view revision = "usa", u32 version = 1,
                         std::span<const Format> catalog = Formats());

} // namespace bof3::assets::formats
