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
constexpr usize kVabAdpcmFrameBytes = assets::codecs::adpcm::kBlockBytes;
constexpr u8 kAdpcmFlagLoopEnd = assets::codecs::adpcm::kFlagLoopEnd;
constexpr u8 kAdpcmFlagRepeat = assets::codecs::adpcm::kFlagRepeat;
constexpr u8 kAdpcmFlagLoopStart = assets::codecs::adpcm::kFlagLoopStart;
constexpr f32 kPcmNorm = 32768.0f;
constexpr u32 kVabProgramBlockBytes = 0x200u;
constexpr u32 kVabToneBytes = 0x20u;
constexpr usize kVabMaxTonesPerProgram = 16u;
constexpr u16 kEmiTypeVabHeader = 6u;
constexpr u16 kEmiTypeVabBody = 7u;
constexpr u16 kEmiTypeSeq = 9u;
constexpr u16 kEmiTypeSep = 10u;
constexpr u8 kVabToneReverbMode = 4u;

// SPU ADPCM blocks hold 28 little-nibble-first samples and one predictor pair.
// https://psx-spx.consoledev.net/soundprocessingunitspu/
Sample DecodeSampleRaw(ByteSpan blocks) {
    Sample out;
    out.pcm.reserve((blocks.size() / kVabAdpcmFrameBytes) * kAdpcmSamplesPerBlock);
    assets::codecs::adpcm::PredictorState state{};
    std::array<i16, kAdpcmSamplesPerBlock> decoded{};
    for (usize offset = 0u; offset + kVabAdpcmFrameBytes <= blocks.size(); offset += kVabAdpcmFrameBytes) {
        const ByteSpan block = blocks.subspan(offset, kVabAdpcmFrameBytes);
        const u8 flags = std::to_integer<u8>(block[1u]);
        if ((flags & kAdpcmFlagLoopStart) != 0u) out.loop = out.pcm.size();
        assets::codecs::adpcm::DecodeBlock(block, state, decoded);
        for (const i16 sample : decoded) out.pcm.push_back(static_cast<f32>(sample) / kPcmNorm);
        if ((flags & kAdpcmFlagLoopEnd) == 0u) continue;
        out.repeats = (flags & kAdpcmFlagRepeat) != 0u;
        break;
    }
    return out;
}

// Empty slots and silent padding blocks are not sound cues.
bool HasSignalRaw(ByteSpan blocks) noexcept {
    for (usize offset = 0u; offset + kVabAdpcmFrameBytes <= blocks.size(); offset += kVabAdpcmFrameBytes) {
        const auto nibbles = blocks.subspan(offset + 2u, kVabAdpcmNibbleBytes);
        if (std::ranges::any_of(nibbles, [](byte b) { return b != byte{}; })) return true;
        if ((std::to_integer<u8>(blocks[offset + 1u]) & kAdpcmFlagLoopEnd) != 0u) break;
    }
    return false;
}

void ReadEntryRange(io::ByteSource& source, const EmiEntry& entry, std::vector<byte>& buf) {
    buf.resize(entry.size);
    if (entry.size > 0u && !io::ReadExact(source, entry.offset, buf)) {
        throw std::runtime_error("short EMI entry read");
    }
}

const EmiEntry& FindTocEntry(const EmiArchive& toc, u32 address, u16 type) {
    for (const auto& entry : toc.entries) {
        if (entry.file_type == type && entry.ram_ptr == address) return entry;
    }
    throw std::runtime_error("missing catalog archive entry");
}

void IndexSamples(io::ByteSource& source, const EmiArchive& toc, const EmiEntry& file, StrView path,
                  std::vector<byte>& header_buf, std::vector<byte>& body_buf, std::vector<Track>& tracks) {
    const auto& body_entry = FindTocEntry(toc, file.ram_ptr, kEmiTypeVabBody);
    ReadEntryRange(source, file, header_buf);
    const auto header = ParseVabHeader(header_buf);
    ReadEntryRange(source, body_entry, body_buf);
    ValidateBank(header, ByteSpan{body_buf});
    ByteSpan blocks = body_buf;
    for (u32 i = 1; i <= header.sample_count; ++i) {
        const usize byte_count = static_cast<usize>(header.sample_sizes[i] / 2u) * kVabAdpcmFrameBytes;
        if (HasSignalRaw(blocks.first(byte_count))) tracks.push_back({Str(path), file.ram_ptr, i, TrackKind::Sample});
        blocks = blocks.subspan(byte_count);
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
    const ByteSpan body = Entry(archive, address, kEmiTypeVabBody);
    ValidateBank(header, body);
    ByteSpan blocks = body;
    samples.resize(static_cast<usize>(header.sample_count) + 1u);
    for (usize i = 1; i < samples.size(); ++i) {
        const usize byte_count = static_cast<usize>(header.sample_sizes[i] / 2u) * kVabAdpcmFrameBytes;
        if (byte_count > blocks.size()) throw std::runtime_error("VAB sample block exceeds body bounds");
        samples[i] = DecodeSampleRaw(blocks.first(byte_count));
        blocks = blocks.subspan(byte_count);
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
    auto file = disc.OpenFile(path);
    if (!file) throw std::runtime_error(file.error());
    const u64 file_size = (*file)->size();
    if (file_size < kEmiSectorSize) throw std::runtime_error("invalid EMI archive: file is shorter than the header");
    std::array<byte, kEmiSectorSize> toc_sector{};
    if (!io::ReadExact(**file, 0u, toc_sector)) throw std::runtime_error("short disc file read: " + Str(path));
    const auto toc = ParseEmiToc(toc_sector, file_size);
    std::vector<byte> header_buf;
    std::vector<byte> body_buf;
    std::vector<byte> sep_buf;
    for (const auto& entry : toc.entries) {
        if (entry.file_type == kEmiTypeSep || entry.file_type == kEmiTypeSeq) {
            ReadEntryRange(**file, entry, sep_buf);
            if (entry.file_type == kEmiTypeSep) {
                const auto package = ParseSep(sep_buf);
                for (u32 i = 0; i < package.sequences.size(); ++i) {
                    if (HasNotes(package.sequences[i])) {
                        tracks.push_back({Str(path), entry.ram_ptr, i, TrackKind::Music});
                    }
                }
            } else if (!sep_buf.empty()) {
                try {
                    const auto package = ParseSep(sep_buf);
                    for (u32 i = 0; i < package.sequences.size(); ++i) {
                        if (HasNotes(package.sequences[i])) {
                            tracks.push_back({Str(path), entry.ram_ptr, i, TrackKind::Music});
                        }
                    }
                } catch (...) {
                    // Type-9 entry may be a raw SEQ container rather than SEP; skip cleanly during catalog indexing.
                }
            }
        } else if (entry.file_type == kEmiTypeVabHeader) {
            IndexSamples(**file, toc, entry, path, header_buf, body_buf, tracks);
        }
    }
}

struct HydratedSpuProgram {
    u32 sample_addr = 0u;
    u32 loop_addr = 0u;
    u16 adsr1 = 0x00FFu;
    u16 adsr2 = 0x000Fu;
    u8 base_note = 60u;
    u8 volume = 127u;
    u8 pan = 64u;
    bool reverb = false;
    bool valid = false;
};

struct HydratedSpuBank {
    std::vector<byte> adpcm_body{};
    std::array<HydratedSpuProgram, kVabProgramCount> programs{};
};

// Hydrates raw ADPCM sample RAM and SPU program descriptors directly from a mounted disc EMI VAB entry.
HydratedSpuBank HydrateDiscSpuBank(const EmiArchive& archive, u32 address) {
    const VabHeader header = ParseVabHeader(Entry(archive, address, kEmiTypeVabHeader));
    const ByteSpan body = Entry(archive, address, kEmiTypeVabBody);
    ValidateBank(header, body);

    HydratedSpuBank out{};
    out.adpcm_body.assign(body.begin(), body.end());

    std::vector<u32> sample_offsets(static_cast<usize>(header.sample_count) + 1u, 0u);
    std::vector<u32> sample_loops(static_cast<usize>(header.sample_count) + 1u, 0u);
    u32 cursor = 0u;
    for (usize i = 1u; i < sample_offsets.size(); ++i) {
        const u32 byte_count = static_cast<u32>(header.sample_sizes[i] / 2u) * static_cast<u32>(kVabAdpcmFrameBytes);
        if (static_cast<usize>(cursor) + static_cast<usize>(byte_count) > body.size()) {
            throw std::runtime_error("VAB sample block exceeds body bounds");
        }
        sample_offsets[i] = cursor;
        sample_loops[i] = cursor;
        for (u32 off = 0u; off + kVabAdpcmFrameBytes <= byte_count; off += static_cast<u32>(kVabAdpcmFrameBytes)) {
            const u8 flags = std::to_integer<u8>(body[static_cast<usize>(cursor + off) + 1u]);
            if ((flags & kAdpcmFlagLoopStart) != 0u) {
                sample_loops[i] = cursor + off;
                break;
            }
            if ((flags & kAdpcmFlagLoopEnd) != 0u) break;
        }
        cursor += byte_count;
    }

    usize block = 0u;
    for (usize p = 0u; p < header.programs.size(); ++p) {
        const u8 tone_count = header.programs[p].tones;
        if (tone_count == 0u) continue;
        if (block >= header.blocks.size()) break;
        for (usize t = 0u; t < tone_count && t < header.blocks[block].size(); ++t) {
            const VabTone& tone = header.blocks[block][t];
            if (tone.sample == 0u || tone.sample >= sample_offsets.size()) continue;
            const u32 prog_vol = (u32{tone.volume} * u32{header.programs[p].volume}) / 127u;
            out.programs[p] = HydratedSpuProgram{
                .sample_addr = sample_offsets[tone.sample],
                .loop_addr = sample_loops[tone.sample],
                .adsr1 = tone.adsr1,
                .adsr2 = tone.adsr2,
                .base_note = tone.center,
                .volume = static_cast<u8>(std::min<u32>(prog_vol, 127u)),
                .pan = tone.pan,
                .reverb = (tone.mode == kVabToneReverbMode),
                .valid = true,
            };
            break;
        }
        ++block;
    }
    return out;
}

} // namespace bof3::assets::import::sound
