#include <bof3/assets/formats/cues.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <utility>

namespace bof3::assets::formats {
namespace {

constexpr u32 kBankCapacity = 31;
constexpr usize kCueRecordBytes = 4;
constexpr usize kCueVoiceByteOffset = 3;
constexpr u8 kMaxAliasBank = 7;
constexpr u8 kMaxProgram = 127;
constexpr u8 kUseCueVolumeFlag = 128;
constexpr u32 kUseCueVolumeBit = 7;
constexpr u8 kMaxTone = 15;
constexpr u8 kMaxGroup = 15;
constexpr u32 kToneShiftBits = 4;
constexpr u8 kMaxLayers = 3;
constexpr u8 kMaxVoice = 31;
constexpr u32 kLayersShiftBits = 5;

void Validate(Cue cue) {
    if (cue.alias_bank > kMaxAliasBank || cue.program > kMaxProgram || cue.tone > kMaxTone || cue.group > kMaxGroup ||
        cue.layers > kMaxLayers || cue.voice > kMaxVoice)
        throw std::runtime_error("invalid cue field or reserved bit");
}

} // namespace

CueTable ParseCues(wire::Bytes bytes) {
    if (bytes.size() % kCueRecordBytes || bytes.size() / kCueRecordBytes > kBankCapacity)
        throw std::runtime_error("invalid cue table length");
    std::vector<Cue> records;
    for (usize i = 0; i < bytes.size(); i += kCueRecordBytes) {
        auto program = wire::Octet(bytes, i + 1);
        auto tone = wire::Octet(bytes, i + 2);
        auto voice = wire::Octet(bytes, i + kCueVoiceByteOffset);
        Cue cue{wire::Octet(bytes, i),
                u8(program & kMaxProgram),
                u8(tone >> kToneShiftBits),
                u8(tone & kMaxGroup),
                u8(voice >> kLayersShiftBits),
                u8(voice & kMaxVoice),
                bool(program & kUseCueVolumeFlag)};
        Validate(cue);
        records.push_back(cue);
    }
    return {std::move(records)};
}

wire::Buffer EncodeCues(const CueTable& table) {
    if (table.records.size() > kBankCapacity) throw std::runtime_error("too many cues");
    wire::Buffer out;
    for (auto cue : table.records) {
        Validate(cue);
        out.insert(out.end(),
                   {std::byte{cue.alias_bank}, std::byte(cue.program | (cue.use_cue_volume << kUseCueVolumeBit)),
                    std::byte(cue.tone << kToneShiftBits | cue.group),
                    std::byte(cue.layers << kLayersShiftBits | cue.voice)});
    }
    return out;
}

} // namespace bof3::assets::formats
