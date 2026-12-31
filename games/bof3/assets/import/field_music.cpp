#include <engine/core/bytes.hpp>

#include "catalog.hpp"
#include "disc_layout.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace bof3::assets::import {
namespace {

// SLUS_004.22 offsets include its EXE header. GAME + 0xac90 resolves a tile to
// the first matching rectangle. GAME + 0xab80 evaluates conditional music.
constexpr usize kRoomDirectory = 0xeb164;
constexpr usize kVariations = 0xebe40;
constexpr usize kScores = 0xebeb8;
constexpr usize kScoreCount = 165u;
constexpr usize kExeHeaderBytes = 2048u;
constexpr usize kWordBytes = 4u;
constexpr usize kVariationRowBytes = 8u;
constexpr usize kVariationEntryBytes = 3u;
constexpr u32 kNoMusicIndex = 255u;
constexpr u32 kFlagsPerBank = 64u;
constexpr usize kZoneRowBytes = 8u;
constexpr usize kZoneEndYOffset = 3u;
constexpr usize kZoneEncounterRateOffset = 4u;
constexpr usize kZoneRoomOffset = 5u;
constexpr usize kZoneMusicOffset = 6u;
constexpr usize kZoneConditionalOffset = 7u;
constexpr usize kScoreNameIndexOffset = 3u;
constexpr u32 kSuppressBattleMusicFlag = 64u;
constexpr u16 kEmiDirBgm = 209u;
constexpr usize kBgmTitleIndex = 0x8Du;
constexpr usize kBgmCommu02Index = 0x94u;
constexpr usize kBgmEndingPreludeIndex = 0x96u;
constexpr usize kBgmEndingEpilogueIndex = 0xA0u;

struct CanonicalBgmTrackRow {
    u16 bank_offset = 0u;
    u8 sep_slot = 0u;
    u8 sequence = 0u;
};

// Canonical 165-row retail g_BGMTracks numeric slot table (offsets relative to EMI_DIR_BGM = 209).
// Pure disc-index metadata only; all audio bytes are read strictly from the user's mounted disc at runtime.
constexpr std::array<CanonicalBgmTrackRow, kScoreCount> kCanonicalBgmTracks{{
    {0u, 0u, 0u},  {0u, 0u, 1u},  {4u, 0u, 1u},  {1u, 0u, 0u},  {2u, 0u, 0u},  {3u, 0u, 0u},  {4u, 0u, 0u},
    {5u, 0u, 0u},  {6u, 0u, 0u},  {7u, 0u, 2u},  {7u, 0u, 0u},  {7u, 0u, 1u},  {8u, 0u, 0u},  {8u, 0u, 1u},
    {5u, 0u, 1u},  {9u, 0u, 0u},  {10u, 0u, 0u}, {10u, 0u, 1u}, {10u, 0u, 2u}, {11u, 0u, 0u}, {11u, 0u, 1u},
    {13u, 0u, 0u}, {13u, 0u, 1u}, {14u, 0u, 0u}, {15u, 0u, 0u}, {15u, 0u, 1u}, {15u, 0u, 2u}, {16u, 0u, 0u},
    {16u, 0u, 1u}, {16u, 0u, 2u}, {17u, 0u, 0u}, {17u, 0u, 1u}, {17u, 0u, 2u}, {18u, 0u, 0u}, {18u, 0u, 1u},
    {19u, 0u, 0u}, {24u, 0u, 1u}, {19u, 0u, 1u}, {19u, 0u, 2u}, {24u, 0u, 2u}, {20u, 0u, 0u}, {20u, 0u, 1u},
    {20u, 0u, 2u}, {21u, 0u, 0u}, {22u, 0u, 0u}, {23u, 0u, 0u}, {24u, 0u, 0u}, {25u, 0u, 0u}, {26u, 0u, 0u},
    {28u, 0u, 0u}, {28u, 0u, 1u}, {80u, 0u, 0u}, {30u, 0u, 0u}, {30u, 0u, 1u}, {31u, 0u, 0u}, {31u, 0u, 1u},
    {32u, 0u, 0u}, {32u, 0u, 1u}, {38u, 0u, 2u}, {32u, 0u, 2u}, {49u, 0u, 0u}, {49u, 0u, 1u}, {48u, 0u, 0u},
    {26u, 0u, 1u}, {26u, 0u, 2u}, {27u, 0u, 0u}, {35u, 0u, 0u}, {50u, 0u, 0u}, {38u, 0u, 0u}, {38u, 0u, 1u},
    {46u, 0u, 1u}, {40u, 0u, 0u}, {51u, 0u, 2u}, {51u, 0u, 3u}, {44u, 0u, 0u}, {44u, 0u, 3u}, {34u, 0u, 0u},
    {33u, 0u, 0u}, {44u, 0u, 2u}, {44u, 0u, 1u}, {46u, 0u, 0u}, {51u, 0u, 0u}, {51u, 0u, 1u}, {27u, 0u, 1u},
    {26u, 0u, 3u}, {28u, 0u, 2u}, {46u, 0u, 2u}, {41u, 0u, 0u}, {41u, 0u, 1u}, {42u, 0u, 0u}, {53u, 0u, 0u},
    {43u, 0u, 0u}, {43u, 0u, 1u}, {43u, 0u, 2u}, {53u, 0u, 1u}, {56u, 0u, 0u}, {66u, 0u, 2u}, {57u, 0u, 0u},
    {66u, 0u, 0u}, {66u, 0u, 1u}, {12u, 0u, 0u}, {12u, 0u, 1u}, {45u, 0u, 0u}, {35u, 0u, 1u}, {21u, 0u, 1u},
    {32u, 0u, 3u}, {45u, 0u, 1u}, {55u, 0u, 0u}, {55u, 0u, 1u}, {55u, 0u, 2u}, {55u, 0u, 3u}, {61u, 0u, 0u},
    {64u, 0u, 0u}, {63u, 0u, 0u}, {67u, 0u, 0u}, {9u, 0u, 1u},  {14u, 0u, 1u}, {29u, 0u, 0u}, {29u, 0u, 1u},
    {36u, 0u, 0u}, {37u, 0u, 0u}, {48u, 0u, 1u}, {47u, 0u, 0u}, {50u, 0u, 1u}, {39u, 0u, 0u}, {39u, 0u, 1u},
    {11u, 0u, 2u}, {12u, 0u, 2u}, {52u, 0u, 0u}, {52u, 0u, 1u}, {65u, 0u, 1u}, {58u, 0u, 0u}, {58u, 0u, 1u},
    {58u, 0u, 2u}, {59u, 0u, 0u}, {59u, 0u, 1u}, {59u, 0u, 2u}, {59u, 0u, 3u}, {60u, 0u, 0u}, {60u, 0u, 1u},
    {62u, 0u, 0u}, {79u, 0u, 0u}, {65u, 0u, 0u}, {68u, 0u, 0u}, {68u, 0u, 1u}, {69u, 0u, 0u}, {54u, 0u, 0u},
    {54u, 0u, 1u}, {54u, 0u, 2u}, {63u, 0u, 1u}, {78u, 0u, 0u}, {71u, 0u, 0u}, {72u, 0u, 0u}, {73u, 0u, 0u},
    {74u, 0u, 0u}, {75u, 0u, 0u}, {76u, 0u, 0u}, {77u, 0u, 0u}, {62u, 0u, 1u}, {76u, 0u, 3u}, {78u, 0u, 1u},
    {56u, 0u, 1u}, {70u, 0u, 0u}, {24u, 0u, 3u}, {36u, 0u, 1u},
}};
static_assert(kCanonicalBgmTracks[kBgmTitleIndex].bank_offset == 79u &&
              kCanonicalBgmTracks[kBgmTitleIndex].sequence == 0u);
static_assert(kCanonicalBgmTracks[kBgmCommu02Index].bank_offset == 54u &&
              kCanonicalBgmTracks[kBgmCommu02Index].sequence == 2u);
static_assert(kCanonicalBgmTracks[kBgmEndingPreludeIndex].bank_offset == 78u &&
              kCanonicalBgmTracks[kBgmEndingPreludeIndex].sequence == 0u);
static_assert(kCanonicalBgmTracks[kBgmEndingEpilogueIndex].bank_offset == 78u &&
              kCanonicalBgmTracks[kBgmEndingEpilogueIndex].sequence == 1u);

ByteSpan Bytes(ByteSpan data, usize offset, usize size) {
    if (offset > data.size() || size > data.size() - offset) throw std::runtime_error("truncated music table");
    return data.subspan(offset, size);
}

u32 Word(ByteSpan data, usize at) {
    return core::LoadLe<u32>(Bytes(data, at, kWordBytes).data());
}

usize Pointer(ByteSpan data, usize at) {
    const auto address = Word(data, at);
    const auto base = Word(data, 24);
    if (address < base) throw std::runtime_error("invalid room data pointer");
    return kExeHeaderBytes + usize{address - base};
}

u32 Octet(ByteSpan data, usize at) {
    return std::to_integer<u32>(data[at]);
}

u32 Score(u32 index) {
    if (index == kNoMusicIndex) return 0; // No music in this room.
    if (index >= kScoreCount) throw std::runtime_error("invalid room music index");
    return index + 1;
}

void Conditional(ByteSpan data, u32 index, MusicZone& zone) {
    const usize row = kVariations + index * kVariationRowBytes;
    if (row >= kScores) throw std::runtime_error("invalid conditional score");
    const auto count = Octet(Bytes(data, row, kVariationRowBytes), kZoneEncounterRateOffset);
    const auto list = Bytes(data, Pointer(data, row), count * kVariationEntryBytes + 1);
    for (usize i = 0; i < count; ++i) {
        const u32 bank = Octet(list, i * kVariationEntryBytes + 1);
        const u32 bit = Octet(list, i * kVariationEntryBytes + 2);
        // Flag indices can spill into the following eight-byte bank.
        zone.variations.emplace_back(FieldStory::LocalFlag(bank + bit / kFlagsPerBank, bit % kFlagsPerBank),
                                     Score(Octet(list, i * kVariationEntryBytes)));
    }
    zone.music = Score(Octet(list, count * kVariationEntryBytes));
}

} // namespace

void DecodeMusicZones(ByteSpan data, usize area, FieldMap& out) {
    constexpr usize kAreas = 200;
    if (area >= kAreas) throw std::runtime_error("invalid room directory index");
    const auto start = Pointer(data, kRoomDirectory + area * kWordBytes);
    const auto end = area + 1 == kAreas ? kRoomDirectory : Pointer(data, kRoomDirectory + (area + 1) * kWordBytes);
    if (end < start || end > kRoomDirectory || (end - start) % kZoneRowBytes)
        throw std::runtime_error("invalid room directory entry");
    for (usize at = start; at < end; at += kZoneRowBytes) {
        const auto row = Bytes(data, at, kZoneRowBytes);
        MusicZone zone{};
        zone.start = Vec2{Octet(row, 0), Octet(row, 1)};
        zone.end = Vec2{Octet(row, 2) + 1, Octet(row, kZoneEndYOffset) + 1};
        zone.encounter_rate = row.size() > kZoneEncounterRateOffset ? Octet(row, kZoneEncounterRateOffset) : 0u;
        zone.room = Octet(row, kZoneRoomOffset);
        if (Octet(row, kZoneConditionalOffset))
            Conditional(data, Octet(row, kZoneMusicOffset), zone);
        else
            zone.music = Score(Octet(row, kZoneMusicOffset));
        out.music_zones.push_back(std::move(zone));
    }
}

// SLUS + 0xcbbbc compares file numbers before loading a new package. Resolve
// the LBA to the actual disc filename, including alternate packages like BGM002A.
void LoadScores(const CatalogSource& disc, GameContent& content) {
    const auto data = disc.ReadFile("slus_004.22");
    if (!data) throw std::runtime_error(data.error());
    const auto files = disc.ListFiles(".emi");
    const auto package = [&](u16 file) {
        const auto lba = DiscSector(*data, file);
        if (!lba || !*lba) throw std::runtime_error("invalid score file slot");
        const auto it = std::ranges::find(files, *lba, &DiscFileEntry::lba);
        if (it == files.end()) throw std::runtime_error("unknown score package");
        return std::filesystem::path(it->path).stem().string();
    };
    content.scores.reserve(kScoreCount);
    for (usize i = 0; i < kScoreCount; ++i) {
        u16 file = static_cast<u16>(kEmiDirBgm + kCanonicalBgmTracks[i].bank_offset);
        u32 sequence = kCanonicalBgmTracks[i].sequence;
        if (kScores + (i + 1u) * kWordBytes <= data->size()) {
            const auto row = Bytes(*data, kScores + i * kWordBytes, kWordBytes);
            file = core::LoadLe<u16>(row.data());
            if (Octet(row, 2) != 0) throw std::runtime_error("invalid score bank");
            sequence = Octet(row, kScoreNameIndexOffset);
        }
        content.scores.push_back(ScoreName(package(file), sequence));
    }

    // GAME + 0x25a0 resolves encounter IDs through two tables. Bit 6 is
    // copied to 0x80146325 and suppresses both battle and outcome music.
    const auto archive = ReadArchive(disc, "bin/etc/game.emi");
    const auto game = Entry(archive, 0x80195800);
    constexpr usize kEncounters = 0x37f8c;
    constexpr usize kPackages = 0x3806c;
    for (usize i = kEncounters; i < kPackages; i += kWordBytes) {
        const auto row = Bytes(game, i, kWordBytes);
        const auto slot = Octet(row, kScoreNameIndexOffset);
        const auto id = core::LoadLe<u16>(Bytes(game, kPackages + slot * 2, 2).data());
        content.battle_packages.push_back((Octet(row, 0) & kSuppressBattleMusicFlag) ? Str{} : package(id));
    }
}

} // namespace bof3::assets::import
