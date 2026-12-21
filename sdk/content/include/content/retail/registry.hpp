#pragma once

#include <content/retail/addresses.hpp>

#include <any>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace content::retail {

// Borrowed bytes and address profile must outlive probing and decoding.
struct Input {
    std::span<const std::byte> bytes;
    std::uint16_t type = 0;
    std::uint32_t address = 0;
    std::reference_wrapper<const EntryAddresses> layout = usa_addresses;
};

struct Format {
    std::string_view id;
    std::string_view family;
    bool (*probe)(Input);
    std::any (*decode)(Input);
    std::vector<std::byte> (*encode)(const std::any&);
    std::string_view revision = "usa";
    unsigned version = 1;

    // Probes select candidates. Full validation always traverses the actual parser.
    void validate(Input input) const { (void)decode(input); }
};

template <auto Read, auto Write>
constexpr Format codec(std::string_view id, std::string_view family, bool (*probe)(Input)) {
    return {id, family, probe, [](Input input) -> std::any { return Read(input); },
            [](const std::any& value) {
                auto typed = std::any_cast<decltype(Read(Input{}))>(&value);
                if (!typed) throw std::invalid_argument("wrong definition for codec");
                return Write(*typed);
            }};
}

std::span<const Format> formats();
// Whole EMI entries only. Unknown placements return nullptr. Decode validates the candidate.
const Format* classify_entry(Input input);
const Format& find_format(std::string_view id, std::string_view revision = "usa", unsigned version = 1,
                          std::span<const Format> catalog = formats());

} // namespace content::retail
