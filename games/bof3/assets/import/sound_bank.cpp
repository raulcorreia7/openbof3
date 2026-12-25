#include <bof3/assets/codecs/adpcm.hpp>

#include "sound_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace bof3::assets::import::sound {
namespace {

using namespace bof3::assets::formats;

constexpr usize kAdpcmSamplesPerBlock = assets::codecs::adpcm::kBlockSamples;
constexpr u8 kAdpcmFlagLoopEnd = assets::codecs::adpcm::kFlagLoopEnd;
constexpr u8 kAdpcmFlagRepeat = assets::codecs::adpcm::kFlagRepeat;
constexpr u8 kAdpcmFlagLoopStart = assets::codecs::adpcm::kFlagLoopStart;
constexpr f32 kPcmNorm = 32768.0f;
constexpr u32 kVabProgramBlockBytes = 0x200u;
constexpr u32 kVabToneBytes = 0x20u;
constexpr usize kVabMaxTonesPerProgram = 16u;
constexpr u16 kEmiTypeVabHeader = 6u;
constexpr u16 kEmiTypeVabBody = 7u;
constexpr u16 kEmiTypeSep = 10u;

// SPU ADPCM blocks hold 28 little-nibble-first samples and one predictor pair.
// https://psx-spx.consoledev.net/soundprocessingunitspu/
Sample DecodeSample(Span<AdpcmFrame> blocks) {
    Sample out;
    out.pcm.reserve(blocks.size() * kAdpcmSamplesPerBlock);
    assets::codecs::adpcm::PredictorState state{};
    std::array<byte, assets::codecs::adpcm::kBlockBytes> raw_block{};
    std::array<i16, kAdpcmSamplesPerBlock> decoded{};
    for (const auto& block : blocks) {
        if ((block.flags & kAdpcmFlagLoopStart) != 0) out.loop = out.pcm.size();
        raw_block[0] = static_cast<byte>(block.filter_shift);
        raw_block[1] = static_cast<byte>(block.flags);
        std::memcpy(raw_block.data() + 2u, block.nibbles.data(), block.nibbles.size());
        assets::codecs::adpcm::DecodeBlock(raw_block, state, decoded);
        for (const i16 sample : decoded) out.pcm.push_back(static_cast<f32>(sample) / kPcmNorm);
        if ((block.flags & kAdpcmFlagLoopEnd) == 0) continue;
        out.repeats = (block.flags & kAdpcmFlagRepeat) != 0;
        break;
    }
    return out;
}

// Empty slots and silent padding blocks are not sound cues.
bool HasSignal(Span<AdpcmFrame> blocks) {
    for (const auto& block : blocks) {
        if (std::ranges::any_of(block.nibbles, [](byte b) { return b != byte{}; })) return true;
        if ((block.flags & kAdpcmFlagLoopEnd) != 0) break;
    }
    return false;
}

void IndexSamples(const EmiArchive& archive, const EmiEntry& file, StrView path, std::vector<Track>& tracks) {
    const auto header = ParseVabHeader(file.payload);
    const auto body = ParseVabBody(Entry(archive, file.ram_ptr, kEmiTypeVabBody));
    ValidateBank(header, body);
    auto blocks = Span<AdpcmFrame>(body.frames);
    for (u32 i = 1; i <= header.sample_count; ++i) {
        const usize count = header.sample_sizes[i] / 2u;
        if (HasSignal(blocks.first(count))) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Sample});
        blocks = blocks.subspan(count);
    }
}

void ValidateProgramTones(const VabHeader& header, usize program_index, usize block, u8 tone_count,
                          usize total_tone_bytes) {
    if (tone_count > kVabMaxTonesPerProgram) throw std::runtime_error("VAB program tone count exceeds 16");
    if (block >= header.blocks.size()) throw std::runtime_error("VAB program block offset out of bounds");
    const u32 byte_offset = static_cast<u32>(block) * kVabProgramBlockBytes;
    if (static_cast<usize>(byte_offset) + static_cast<usize>(tone_count) * kVabToneBytes > total_tone_bytes) {
        throw std::runtime_error("VAB program tone byte span exceeds block table");
    }
    for (usize t = 0; t < tone_count; ++t) {
        if (header.blocks[block][t].program != program_index) {
            throw std::runtime_error("VAB tone block program ownership mismatch");
        }
    }
}

} // namespace

Bank::Bank(const EmiArchive& archive, u32 address)
    : header(ParseVabHeader(Entry(archive, address, kEmiTypeVabHeader))) {
    const auto body = ParseVabBody(Entry(archive, address, kEmiTypeVabBody));
    ValidateBank(header, body);
    auto blocks = Span<AdpcmFrame>(body.frames);
    samples.resize(static_cast<usize>(header.sample_count) + 1u);
    for (usize i = 1; i < samples.size(); ++i) {
        const usize count = header.sample_sizes[i] / 2u;
        if (count > blocks.size()) throw std::runtime_error("VAB sample block exceeds body bounds");
        samples[i] = DecodeSample(blocks.first(count));
        blocks = blocks.subspan(count);
    }

    const usize total_tone_bytes = header.blocks.size() * kVabProgramBlockBytes;
    usize block = 0;
    usize total_tones = 0;
    for (usize i = 0; i < header.programs.size(); ++i) {
        const u8 tone_count = header.programs[i].tones;
        if (tone_count == 0u) continue;
        ValidateProgramTones(header, i, block, tone_count, total_tone_bytes);
        program_offsets[i] =
            ProgramToneLayout{block, static_cast<u32>(block) * kVabProgramBlockBytes, tone_count, true};
        total_tones += tone_count;
        ++block;
    }
    if (block != header.blocks.size() || total_tones != header.tone_count) {
        throw std::runtime_error("VAB program offset table does not match header tone counts");
    }
}

Span<const VabTone> Bank::ProgramTones(usize program_index) const noexcept {
    if (program_index >= program_offsets.size()) return {};
    const auto& layout = program_offsets[program_index];
    if (!layout.valid || layout.block_index >= header.blocks.size()) return {};
    const usize count = std::min<usize>(layout.tone_count, header.blocks[layout.block_index].size());
    return {header.blocks[layout.block_index].data(), count};
}

void IndexArchive(const DiscSource& disc, StrView path, std::vector<Track>& tracks) {
    const auto archive = ReadArchive(disc, path);
    for (const auto& file : archive.entries) {
        if (file.file_type == kEmiTypeSep) {
            const auto package = ParseSep(file.payload);
            for (u32 i = 0; i < package.sequences.size(); ++i) {
                if (HasNotes(package.sequences[i])) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Music});
            }
        } else if (file.file_type == kEmiTypeVabHeader) {
            IndexSamples(archive, file, path, tracks);
        }
    }
}

} // namespace bof3::assets::import::sound
