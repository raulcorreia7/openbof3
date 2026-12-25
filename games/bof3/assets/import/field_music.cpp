#include <engine/core/bytes.hpp>

#include "catalog.hpp"
#include "disc_layout.hpp"

#include <algorithm>
#include <stdexcept>

namespace bof3::assets::import {
namespace {

// SLUS_004.22 offsets include its EXE header. GAME + 0xac90 resolves a tile to
// the first matching rectangle. GAME + 0xab80 evaluates conditional music.
constexpr usize kRoomDirectory = 0xeb164;
constexpr usize kVariations = 0xebe40;
constexpr usize kScores = 0xebeb8;
constexpr usize kScoreCount = 165;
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
        const auto row = Bytes(*data, kScores + i * kWordBytes, kWordBytes);
        const auto file = core::LoadLe<u16>(row.data());
        if (Octet(row, 2) != 0) throw std::runtime_error("invalid score bank");
        content.scores.push_back(ScoreName(package(file), Octet(row, kScoreNameIndexOffset)));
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
