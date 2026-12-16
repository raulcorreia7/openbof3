#include <foundation/base/bytes.hpp>

#include "catalog.hpp"
#include "disc_layout.hpp"

#include <algorithm>
#include <stdexcept>

namespace bof3::legacy {
namespace {

// SLUS_004.22 offsets include its EXE header. GAME + 0xac90 resolves a tile to
// the first matching rectangle. GAME + 0xab80 evaluates conditional music.
constexpr usize room_directory = 0xeb164;
constexpr usize variations = 0xebe40;
constexpr usize scores = 0xebeb8;
constexpr usize score_count = 165;

ByteSpan bytes(ByteSpan data, usize offset, usize size) {
    if (offset > data.size() || size > data.size() - offset) throw std::runtime_error("truncated music table");
    return data.subspan(offset, size);
}

u32 word(ByteSpan data, usize at) {
    return foundation::base::load_le<u32>(bytes(data, at, 4).data());
}

usize pointer(ByteSpan data, usize at) {
    const auto address = word(data, at);
    const auto base = word(data, 24);
    if (address < base) throw std::runtime_error("invalid room data pointer");
    return 2048u + usize{address - base};
}

u32 octet(ByteSpan data, usize at) {
    return std::to_integer<u32>(data[at]);
}

u32 score(u32 index) {
    if (index == 255) return 0; // No music in this room.
    if (index >= score_count) throw std::runtime_error("invalid room music index");
    return index + 1;
}

void conditional(ByteSpan data, u32 index, MusicZone& zone) {
    const usize row = variations + index * 8;
    if (row >= scores) throw std::runtime_error("invalid conditional score");
    const auto count = octet(bytes(data, row, 8), 4);
    const auto list = bytes(data, pointer(data, row), count * 3 + 1);
    for (usize i = 0; i < count; ++i) {
        const u32 bank = octet(list, i * 3 + 1);
        const u32 bit = octet(list, i * 3 + 2);
        // Flag indices can spill into the following eight-byte bank.
        zone.variations.emplace_back(FieldStory::local_flag(bank + bit / 64, bit % 64), score(octet(list, i * 3)));
    }
    zone.music = score(octet(list, count * 3));
}

} // namespace

void decode_music_zones(ByteSpan data, usize area, FieldMap& out) {
    constexpr usize areas = 200;
    if (area >= areas) throw std::runtime_error("invalid room directory index");
    const auto start = pointer(data, room_directory + area * 4);
    const auto end = area + 1 == areas ? room_directory : pointer(data, room_directory + (area + 1) * 4);
    if (end < start || end > room_directory || (end - start) % 8)
        throw std::runtime_error("invalid room directory entry");
    for (usize at = start; at < end; at += 8) {
        const auto row = bytes(data, at, 8);
        MusicZone zone{};
        zone.start = Vec2{octet(row, 0), octet(row, 1)};
        zone.end = Vec2{octet(row, 2) + 1, octet(row, 3) + 1};
        zone.encounter_rate = row.size() >= 5u ? octet(row, 4) : 0u;
        zone.room = octet(row, 5);
        if (octet(row, 7))
            conditional(data, octet(row, 6), zone);
        else
            zone.music = score(octet(row, 6));
        out.music_zones.push_back(std::move(zone));
    }
}

// SLUS + 0xcbbbc compares file numbers before loading a new package. Resolve
// the LBA to the actual disc filename, including alternate packages like BGM002A.
void load_scores(const DiscCueReader& disc, GameContent& content) {
    const auto data = disc.read_file("slus_004.22");
    if (!data) throw std::runtime_error(data.error());
    const auto files = disc.list_files(".emi");
    const auto package = [&](u16 file) {
        const auto lba = disc_sector(*data, file);
        if (!lba || !*lba) throw std::runtime_error("invalid score file slot");
        const auto it = std::ranges::find(files, *lba, &DiscFileEntry::lba);
        if (it == files.end()) throw std::runtime_error("unknown score package");
        return std::filesystem::path(it->path).stem().string();
    };
    content.scores.reserve(score_count);
    for (usize i = 0; i < score_count; ++i) {
        const auto row = bytes(*data, scores + i * 4, 4);
        const auto file = foundation::base::load_le<u16>(row.data());
        if (octet(row, 2) != 0) throw std::runtime_error("invalid score bank");
        content.scores.push_back(score_name(package(file), octet(row, 3)));
    }

    // GAME + 0x25a0 resolves encounter IDs through two tables. Bit 6 is
    // copied to 0x80146325 and suppresses both battle and outcome music.
    const auto archive = read_archive(disc, "bin/etc/game.emi");
    const auto game = entry(archive, 0x80195800);
    constexpr usize encounters = 0x37f8c;
    constexpr usize packages = 0x3806c;
    for (usize i = encounters; i < packages; i += 4) {
        const auto row = bytes(game, i, 4);
        const auto slot = octet(row, 3);
        const auto id = foundation::base::load_le<u16>(bytes(game, packages + slot * 2, 2).data());
        content.battle_packages.push_back((octet(row, 0) & 64u) ? Str{} : package(id));
    }
}

} // namespace bof3::legacy
