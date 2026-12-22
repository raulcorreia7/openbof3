#include "sound_internal.hpp"

#include <algorithm>
#include <stdexcept>

namespace bof3::importer::sound {
namespace {

using namespace bof3::retail;

constexpr usize kAdpcmSamplesPerBlock = 28u;
constexpr u8 kAdpcmFlagLoopEnd = 1u;
constexpr u8 kAdpcmFlagRepeat = 2u;
constexpr u8 kAdpcmFlagLoopStart = 4u;
constexpr u32 kVabProgramBlockBytes = 0x200u;
constexpr u32 kVabToneBytes = 0x20u;
constexpr usize kVabMaxTonesPerProgram = 16u;
constexpr u16 kEmiTypeVabHeader = 6u;
constexpr u16 kEmiTypeVabBody = 7u;
constexpr u16 kEmiTypeSep = 10u;

// SPU ADPCM blocks hold 28 little-nibble-first samples and one predictor pair.
// https://psx-spx.consoledev.net/soundprocessingunitspu/
Sample decode_sample(Span<AdpcmFrame> blocks) {
    Sample out;
    out.pcm.reserve(blocks.size() * kAdpcmSamplesPerBlock);
    AdpcmHistory history;
    for (const auto& block : blocks) {
        if ((block.flags & kAdpcmFlagLoopStart) != 0) out.loop = out.pcm.size();
        for (usize i = 0; i < kAdpcmSamplesPerBlock; ++i) {
            const i32 nibble = (std::to_integer<i32>(block.nibbles[i / 2u]) >> (4 * static_cast<i32>(i % 2u))) & 15;
            out.pcm.push_back(history.decode(nibble, block.filter_shift));
        }
        if ((block.flags & kAdpcmFlagLoopEnd) == 0) continue;
        out.repeats = (block.flags & kAdpcmFlagRepeat) != 0;
        break;
    }
    return out;
}

// Empty slots and silent padding blocks are not sound cues.
bool has_signal(Span<AdpcmFrame> blocks) {
    for (const auto& block : blocks) {
        if (std::ranges::any_of(block.nibbles, [](byte b) { return b != byte{}; })) return true;
        if ((block.flags & kAdpcmFlagLoopEnd) != 0) break;
    }
    return false;
}

void index_samples(const EmiArchive& archive, const EmiEntry& file, StrView path, std::vector<Track>& tracks) {
    const auto header = parse_vab_header(file.payload);
    const auto body = parse_vab_body(entry(archive, file.ram_ptr, kEmiTypeVabBody));
    validate_bank(header, body);
    auto blocks = Span<AdpcmFrame>(body.frames);
    for (u32 i = 1; i <= header.sample_count; ++i) {
        const usize count = header.sample_sizes[i] / 2u;
        if (has_signal(blocks.first(count))) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Sample});
        blocks = blocks.subspan(count);
    }
}

void validate_program_tones(const VabHeader& header, usize program_index, usize block, u8 tone_count,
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
    : header(parse_vab_header(entry(archive, address, kEmiTypeVabHeader))) {
    const auto body = parse_vab_body(entry(archive, address, kEmiTypeVabBody));
    validate_bank(header, body);
    auto blocks = Span<AdpcmFrame>(body.frames);
    samples.resize(static_cast<usize>(header.sample_count) + 1u);
    for (usize i = 1; i < samples.size(); ++i) {
        const usize count = header.sample_sizes[i] / 2u;
        if (count > blocks.size()) throw std::runtime_error("VAB sample block exceeds body bounds");
        samples[i] = decode_sample(blocks.first(count));
        blocks = blocks.subspan(count);
    }

    const usize total_tone_bytes = header.blocks.size() * kVabProgramBlockBytes;
    usize block = 0;
    usize total_tones = 0;
    for (usize i = 0; i < header.programs.size(); ++i) {
        const u8 tone_count = header.programs[i].tones;
        if (tone_count == 0u) continue;
        validate_program_tones(header, i, block, tone_count, total_tone_bytes);
        program_offsets[i] =
            ProgramToneLayout{block, static_cast<u32>(block) * kVabProgramBlockBytes, tone_count, true};
        total_tones += tone_count;
        ++block;
    }
    if (block != header.blocks.size() || total_tones != header.tone_count) {
        throw std::runtime_error("VAB program offset table does not match header tone counts");
    }
}

Span<const VabTone> Bank::program_tones(usize program_index) const noexcept {
    if (program_index >= program_offsets.size()) return {};
    const auto& layout = program_offsets[program_index];
    if (!layout.valid || layout.block_index >= header.blocks.size()) return {};
    const usize count = std::min<usize>(layout.tone_count, header.blocks[layout.block_index].size());
    return {header.blocks[layout.block_index].data(), count};
}

void index_archive(const DiscSource& disc, StrView path, std::vector<Track>& tracks) {
    const auto archive = read_archive(disc, path);
    for (const auto& file : archive.entries) {
        if (file.file_type == kEmiTypeSep) {
            const auto package = parse_sep(file.payload);
            for (u32 i = 0; i < package.sequences.size(); ++i) {
                if (has_notes(package.sequences[i])) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Music});
            }
        } else if (file.file_type == kEmiTypeVabHeader) {
            index_samples(archive, file, path, tracks);
        }
    }
}

} // namespace bof3::importer::sound
