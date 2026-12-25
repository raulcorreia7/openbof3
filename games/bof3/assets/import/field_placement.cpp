#include "field_placement.hpp"

#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/scalars.hpp>

#include "field_exits.hpp"
#include "field_records.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <span>

namespace bof3::assets::import {
namespace {

using core::LoadBe;
using core::LoadLe;
using core::u16;
using core::u64;

constexpr u32 kAreaLoads = 0x8017F974u;
constexpr u32 kProgram = bof3::assets::formats::kUsaAddresses.modules[6];
constexpr usize kSectorSize = 2048u;
constexpr u8 kEnd = 0xFFu;
constexpr u8 kBranch = 0xF0u;
constexpr u8 kFacingMask = 0x0Fu;
constexpr u32 kFacings = 8u;
constexpr usize kHalfPair = 4u;
constexpr usize kSceneEnd = 3u;

struct Setup {
    usize start;
    usize limit;
};

u8 Octet(std::span<const byte> data, usize at) noexcept {
    return std::to_integer<u8>(data[at]);
}

using Scenes = std::span<const bof3::assets::formats::ActorDefinition>;

bool CompatibleScene(Scenes scenes, std::span<const byte> before, std::span<const byte> after) noexcept {
    const auto source = LoadBe<u16>(before.data() + 1);
    const auto target = LoadBe<u16>(after.data() + 1);
    if (source == target) return true;
    const auto from = std::ranges::find(scenes, source, &bof3::assets::formats::ActorDefinition::id);
    const auto to = std::ranges::find(scenes, target, &bof3::assets::formats::ActorDefinition::id);
    return from != scenes.end() && to != scenes.end() && from->script_section == to->script_section;
}

bool AreaLoadAddress(const FieldPlacement& field, u32& load) noexcept {
    if (field.area >= field::kAreaCount || field.executable.size() < kSectorSize) return false;
    constexpr std::array<char, 8> kMagic = {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'};
    for (usize i = 0; i < kMagic.size(); ++i) {
        if (Octet(field.executable, i) != static_cast<u8>(kMagic[i])) return false;
    }
    const auto base = LoadLe<u32>(field.executable.data() + 0x18);
    if (base > kAreaLoads) return false;

    const auto offset =
        static_cast<u64>(kSectorSize) + (kAreaLoads - base) + static_cast<u64>(field.area) * sizeof(u32);
    if (offset % sizeof(u32) != 0 || offset > field.executable.size() ||
        field.executable.size() - static_cast<usize>(offset) < sizeof(u32)) {
        return false;
    }
    load = LoadLe<u32>(field.executable.data() + static_cast<usize>(offset));
    return true;
}

bool SetupRegion(const FieldPlacement& field, std::span<const byte> module, Setup& region) noexcept {
    if (module.size() < sizeof(u32)) return false;
    if (static_cast<u64>(LoadLe<u32>(module.data())) != static_cast<u64>(field::kFirstAreaModule) + field.area)
        return false;

    u32 area_load = 0;
    if (!AreaLoadAddress(field, area_load) || area_load < kProgram) return false;
    const auto load64 = static_cast<u64>(area_load - kProgram);
    if (load64 >= module.size() || module.size() - static_cast<usize>(load64) < sizeof(u32)) return false;
    const auto load = static_cast<usize>(load64);
    if (load % sizeof(u32) != 0) return false;

    const auto setup_address = LoadLe<u32>(module.data() + load);
    if (setup_address < kProgram) return false;
    const auto setup64 = static_cast<u64>(setup_address - kProgram);
    if (setup64 < sizeof(u32) || setup64 >= load64 || setup64 % sizeof(u32) != 0) return false;
    region = {static_cast<usize>(setup64), load};
    return true;
}

bool ValidAxis(std::span<const byte> before, std::span<const byte> after, usize at, u8 extent) noexcept {
    const auto previous = Octet(before, at);
    const auto flag = Octet(after, at);
    const auto cell = Octet(after, at + 1);
    const auto last = static_cast<u32>(cell) + (flag != 0 ? 1u : 0u);
    if (last >= extent) return false;
    const auto whole = previous == 0 ? 1u : 0u;
    return flag == previous || flag == whole;
}

bool ValidPosition(const FieldPlacement& field, std::span<const byte> before, std::span<const byte> after,
                   usize at) noexcept {
    if (std::ranges::equal(before.subspan(at, kHalfPair), after.subspan(at, kHalfPair))) return true;
    return ValidAxis(before, after, at, field.width) && ValidAxis(before, after, at + 2, field.height);
}

bool ValidActor(const FieldPlacement& field, Scenes scenes, field::Record actor, std::span<const byte> before,
                std::span<const byte> after) noexcept {
    if (actor.position == 0) return std::ranges::equal(before, after);

    if (before[0] != after[0]) {
        if (!actor.facing || (before[0] & byte{kBranch}) != (after[0] & byte{kBranch})) return false;
        if ((std::to_integer<u32>(after[0]) & kFacingMask) >= kFacings) return false;
    }
    if (actor.scene && !CompatibleScene(scenes, before, after)) return false;

    const auto position = static_cast<usize>(actor.position);
    const auto start = actor.scene ? kSceneEnd : 1u;
    if (!std::ranges::equal(before.subspan(start, position - start), after.subspan(start, position - start)))
        return false;
    if (!ValidPosition(field, before, after, position)) return false;
    return std::ranges::equal(before.subspan(position + kHalfPair), after.subspan(position + kHalfPair));
}

constexpr u32 kFamilyShiftBits = 4u;
constexpr usize kWorldSlashOffset = 11u;
constexpr usize kAreaPrefixOffset = 12u;
constexpr usize kAreaPrefixLen = 4u;
constexpr u32 kDecimalBase = 10u;
constexpr u32 kMaxDecimalDigit = 9u;
constexpr usize kCanonicalEntryCount = 4u;

bool ValidateModule(const FieldPlacement& field, Scenes scenes, std::span<const byte> original,
                    std::span<const byte> candidate, Setup setup) noexcept {
    // Exit table prefix edits are validated and rebuilt separately from the setup stream.
    auto at = setup.start;
    while (at < setup.limit && Octet(original, at) != kEnd) {
        const auto op = Octet(original, at);
        usize size = 0;
        if (op < kBranch) {
            const auto& actor = field::kActorRecords[op >> kFamilyShiftBits];
            size = actor.size;
            if (size == 0 || size > setup.limit - at) return false;
            if (!ValidActor(field, scenes, actor, original.subspan(at, size), candidate.subspan(at, size)))
                return false;
        } else {
            size = field::kControlSizes[op - kBranch];
            if (size == 0 || size > setup.limit - at) return false;
            if (!std::ranges::equal(original.subspan(at, size), candidate.subspan(at, size))) return false;
        }
        at += size;
    }
    if (at == setup.limit) return false;
    return std::ranges::equal(original.subspan(at), candidate.subspan(at));
}

void ApplyModule(std::span<byte> original, std::span<const byte> candidate, Setup setup) noexcept {
    auto at = setup.start;
    while (at < setup.limit && Octet(original, at) != kEnd) {
        const auto op = Octet(original, at);
        if (op >= kBranch) {
            at += field::kControlSizes[op - kBranch];
            continue;
        }
        const auto& actor = field::kActorRecords[op >> kFamilyShiftBits];
        if (actor.facing) {
            original[at] = (original[at] & byte{kBranch}) | (candidate[at] & byte{kFacingMask});
        }
        if (actor.position != 0) {
            if (actor.scene) {
                original[at + 1] = candidate[at + 1];
                original[at + 2] = candidate[at + 2];
            }
            const auto position = at + static_cast<usize>(actor.position);
            for (usize i = 0; i < kHalfPair; ++i) original[position + i] = candidate[position + i];
        }
        at += actor.size;
    }
}

bool MatchesAddress(const bof3::assets::formats::EmiEntry& entry, u32 address) noexcept {
    return entry.file_type == 0 && entry.ram_ptr == address;
}

} // namespace

bool CanonicalFieldArea(std::string_view normalized_path, u32& area) noexcept {
    constexpr usize kPathSize = 23;
    if (normalized_path.size() != kPathSize) return false;
    if (!normalized_path.starts_with("bin/world") || !normalized_path.ends_with(".emi") ||
        normalized_path.substr(kAreaPrefixOffset, kAreaPrefixLen) != "area" ||
        normalized_path[kWorldSlashOffset] != '/') {
        return false;
    }
    const auto digit = [](char value) noexcept -> u32 {
        return value >= '0' && value <= '9' ? static_cast<u32>(value - '0') : kDecimalBase;
    };
    const auto world_digits = std::array{digit(normalized_path[9]), digit(normalized_path[10])};
    const auto area_digits =
        std::array{digit(normalized_path[16]), digit(normalized_path[17]), digit(normalized_path[18])};
    if (std::ranges::any_of(world_digits, [](u32 d) { return d > kMaxDecimalDigit; }) ||
        std::ranges::any_of(area_digits, [](u32 d) { return d > kMaxDecimalDigit; })) {
        return false;
    }
    const auto world = world_digits[0] * 10u + world_digits[1];
    const auto parsed = area_digits[0] * 100u + area_digits[1] * 10u + area_digits[2];
    if (parsed >= field::kAreaCount) return false;
    const auto expected_world = std::min(parsed / 38u, 4u);
    if (world != expected_world) return false;
    area = parsed;
    return true;
}

bool CanonicalFieldEntries(const bof3::assets::formats::EmiArchive& archive, u32 area,
                           FieldArchiveEntries& entries) noexcept {
    if (area >= field::kAreaCount) return false;
    FieldArchiveEntries found;
    usize matches = 0;
    const auto take = [&](usize at, bool match, const bof3::assets::formats::EmiEntry*& slot, usize& index) -> bool {
        if (!match) return true;
        if (slot) return false;
        slot = &archive.entries[at];
        index = at;
        ++matches;
        return true;
    };
    for (usize at = 0; at < archive.entries.size(); ++at) {
        const auto& entry = archive.entries[at];
        if (!take(at, MatchesAddress(entry, bof3::assets::formats::kUsaAddresses.map), found.map, found.map_index) ||
            !take(at, MatchesAddress(entry, bof3::assets::formats::kUsaAddresses.cells), found.cells,
                  found.cells_index) ||
            !take(at, MatchesAddress(entry, bof3::assets::formats::kUsaAddresses.actors), found.scenes,
                  found.scenes_index) ||
            !take(at, MatchesAddress(entry, kProgram), found.module, found.module_index)) {
            return false;
        }
    }
    if (matches != kCanonicalEntryCount || !found.module || found.module->payload.size() < sizeof(u32) ||
        LoadLe<u32>(found.module->payload.data()) != field::kFirstAreaModule + area) {
        return false;
    }
    entries = found;
    return true;
}

bool ApplyFieldPlacement(const FieldPlacement& field, std::span<byte> original,
                         std::span<const byte> candidate) noexcept {
    if (field.width == 0 || field.height == 0 || field.area >= field::kAreaCount) return false;
    if (original.size() != candidate.size()) return false;
    Setup setup{};
    if (!SetupRegion(field, std::span<const byte>(original), setup)) return false;
    try {
        const auto scenes = bof3::assets::formats::ParseActors(field.scenes);
        if (!ValidateModule(field, scenes.actors, original, candidate, setup)) return false;
    } catch (const std::exception&) {
        return false;
    }
    if (!ApplyExitChanges(original, candidate, setup.start, setup.limit, field.width, field.height)) return false;
    ApplyModule(original, candidate, setup);
    return true;
}

} // namespace bof3::assets::import
