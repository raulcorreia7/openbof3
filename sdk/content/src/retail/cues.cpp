#include <content/retail/cues.hpp>

#include "wire/wire.hpp"

#include <utility>

namespace content::retail {
namespace {

constexpr unsigned bank_capacity = 31;

void validate(Cue cue) {
    if (cue.alias_bank > 7 || cue.program > 127 || cue.tone > 15 || cue.group > 15 || cue.layers > 3 || cue.voice > 31)
        throw std::runtime_error("invalid cue field or reserved bit");
}

} // namespace

CueTable parse_cues(wire::Bytes bytes) {
    if (bytes.size() % 4 || bytes.size() / 4 > bank_capacity) throw std::runtime_error("invalid cue table length");
    std::vector<Cue> records;
    for (std::size_t i = 0; i < bytes.size(); i += 4) {
        auto program = wire::octet(bytes, i + 1);
        auto tone = wire::octet(bytes, i + 2);
        auto voice = wire::octet(bytes, i + 3);
        Cue cue{wire::octet(bytes, i),    std::uint8_t(program & 127), std::uint8_t(tone >> 4), std::uint8_t(tone & 15),
                std::uint8_t(voice >> 5), std::uint8_t(voice & 31),    bool(program & 128)};
        validate(cue);
        records.push_back(cue);
    }
    return {std::move(records)};
}

wire::Buffer encode_cues(const CueTable& table) {
    if (table.records.size() > bank_capacity) throw std::runtime_error("too many cues");
    wire::Buffer out;
    for (auto cue : table.records) {
        validate(cue);
        out.insert(out.end(), {std::byte{cue.alias_bank}, std::byte(cue.program | (cue.use_cue_volume << 7)),
                               std::byte(cue.tone << 4 | cue.group), std::byte(cue.layers << 5 | cue.voice)});
    }
    return out;
}

} // namespace content::retail
