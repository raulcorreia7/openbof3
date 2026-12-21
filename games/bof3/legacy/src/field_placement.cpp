#include "field_placement.hpp"

#include <content/retail/actors.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/emi.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/scalars.hpp>

#include "field_exits.hpp"
#include "field_records.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <span>

namespace bof3::legacy {
namespace {

using foundation::base::load_be;
using foundation::base::load_le;
using foundation::scalars::u16;
using foundation::scalars::u64;

constexpr u32 kAreaLoads = 0x8017F974u;
constexpr u32 kProgram = content::retail::usa_addresses.modules[6];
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

u8 octet(std::span<const byte> data, usize at) noexcept {
    return std::to_integer<u8>(data[at]);
}

using Scenes = std::span<const content::retail::ActorDefinition>;

bool compatible_scene(Scenes scenes, std::span<const byte> before, std::span<const byte> after) noexcept {
    const auto source = load_be<u16>(before.data() + 1);
    const auto target = load_be<u16>(after.data() + 1);
    if (source == target) return true;
    const auto from = std::ranges::find(scenes, source, &content::retail::ActorDefinition::id);
    const auto to = std::ranges::find(scenes, target, &content::retail::ActorDefinition::id);
    return from != scenes.end() && to != scenes.end() && from->script_section == to->script_section;
}

bool area_load_address(const FieldPlacement& field, u32& load) noexcept {
    if (field.area >= field::area_count || field.executable.size() < kSectorSize) return false;
    constexpr std::array<char, 8> magic = {'P', 'S', '-', 'X', ' ', 'E', 'X', 'E'};
    for (usize i = 0; i < magic.size(); ++i) {
        if (octet(field.executable, i) != static_cast<u8>(magic[i])) return false;
    }
    const auto base = load_le<u32>(field.executable.data() + 0x18);
    if (base > kAreaLoads) return false;

    const auto offset =
        static_cast<u64>(kSectorSize) + (kAreaLoads - base) + static_cast<u64>(field.area) * sizeof(u32);
    if (offset % sizeof(u32) != 0 || offset > field.executable.size() ||
        field.executable.size() - static_cast<usize>(offset) < sizeof(u32)) {
        return false;
    }
    load = load_le<u32>(field.executable.data() + static_cast<usize>(offset));
    return true;
}

bool setup_region(const FieldPlacement& field, std::span<const byte> module, Setup& region) noexcept {
    if (module.size() < sizeof(u32)) return false;
    if (static_cast<u64>(load_le<u32>(module.data())) != static_cast<u64>(field::first_area_module) + field.area)
        return false;

    u32 area_load = 0;
    if (!area_load_address(field, area_load) || area_load < kProgram) return false;
    const auto load64 = static_cast<u64>(area_load - kProgram);
    if (load64 >= module.size() || module.size() - static_cast<usize>(load64) < sizeof(u32)) return false;
    const auto load = static_cast<usize>(load64);
    if (load % sizeof(u32) != 0) return false;

    const auto setup_address = load_le<u32>(module.data() + load);
    if (setup_address < kProgram) return false;
    const auto setup64 = static_cast<u64>(setup_address - kProgram);
    if (setup64 < sizeof(u32) || setup64 >= load64 || setup64 % sizeof(u32) != 0) return false;
    region = {static_cast<usize>(setup64), load};
    return true;
}

bool valid_axis(std::span<const byte> before, std::span<const byte> after, usize at, u8 extent) noexcept {
    const auto previous = octet(before, at);
    const auto flag = octet(after, at);
    const auto cell = octet(after, at + 1);
    const auto last = static_cast<u32>(cell) + (flag != 0 ? 1u : 0u);
    if (last >= extent) return false;
    const auto whole = previous == 0 ? 1u : 0u;
    return flag == previous || flag == whole;
}

bool valid_position(const FieldPlacement& field, std::span<const byte> before, std::span<const byte> after,
                    usize at) noexcept {
    if (std::ranges::equal(before.subspan(at, kHalfPair), after.subspan(at, kHalfPair))) return true;
    return valid_axis(before, after, at, field.width) && valid_axis(before, after, at + 2, field.height);
}

bool valid_actor(const FieldPlacement& field, Scenes scenes, field::Record actor, std::span<const byte> before,
                 std::span<const byte> after) noexcept {
    if (actor.position == 0) return std::ranges::equal(before, after);

    if (before[0] != after[0]) {
        if (!actor.facing || (before[0] & byte{kBranch}) != (after[0] & byte{kBranch})) return false;
        if ((std::to_integer<u32>(after[0]) & kFacingMask) >= kFacings) return false;
    }
    if (actor.scene && !compatible_scene(scenes, before, after)) return false;

    const auto position = static_cast<usize>(actor.position);
    const auto start = actor.scene ? kSceneEnd : 1u;
    if (!std::ranges::equal(before.subspan(start, position - start), after.subspan(start, position - start)))
        return false;
    if (!valid_position(field, before, after, position)) return false;
    return std::ranges::equal(before.subspan(position + kHalfPair), after.subspan(position + kHalfPair));
}

bool validate_module(const FieldPlacement& field, Scenes scenes, std::span<const byte> original,
                     std::span<const byte> candidate, Setup setup) noexcept {
    // Exit table prefix edits are validated and rebuilt separately from the setup stream.
    auto at = setup.start;
    while (at < setup.limit && octet(original, at) != kEnd) {
        const auto op = octet(original, at);
        usize size = 0;
        if (op < kBranch) {
            const auto& actor = field::actor_records[op >> 4u];
            size = actor.size;
            if (size == 0 || size > setup.limit - at) return false;
            if (!valid_actor(field, scenes, actor, original.subspan(at, size), candidate.subspan(at, size)))
                return false;
        } else {
            size = field::control_sizes[op - kBranch];
            if (size == 0 || size > setup.limit - at) return false;
            if (!std::ranges::equal(original.subspan(at, size), candidate.subspan(at, size))) return false;
        }
        at += size;
    }
    if (at == setup.limit) return false;
    return std::ranges::equal(original.subspan(at), candidate.subspan(at));
}

void apply_module(std::span<byte> original, std::span<const byte> candidate, Setup setup) noexcept {
    auto at = setup.start;
    while (at < setup.limit && octet(original, at) != kEnd) {
        const auto op = octet(original, at);
        if (op >= kBranch) {
            at += field::control_sizes[op - kBranch];
            continue;
        }
        const auto& actor = field::actor_records[op >> 4u];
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

bool matches_address(const content::retail::EmiEntry& entry, u32 address) noexcept {
    return entry.file_type == 0 && entry.ram_ptr == address;
}

} // namespace

bool canonical_field_area(std::string_view normalized_path, u32& area) noexcept {
    constexpr usize path_size = 23;
    if (normalized_path.size() != path_size) return false;
    if (!normalized_path.starts_with("bin/world") || !normalized_path.ends_with(".emi") ||
        normalized_path.substr(12, 4) != "area" || normalized_path[11] != '/') {
        return false;
    }
    const auto digit = [](char value) noexcept -> u32 {
        return value >= '0' && value <= '9' ? static_cast<u32>(value - '0') : 10u;
    };
    const auto world_digits = std::array{digit(normalized_path[9]), digit(normalized_path[10])};
    const auto area_digits =
        std::array{digit(normalized_path[16]), digit(normalized_path[17]), digit(normalized_path[18])};
    if (std::ranges::any_of(world_digits, [](u32 d) { return d > 9u; }) ||
        std::ranges::any_of(area_digits, [](u32 d) { return d > 9u; })) {
        return false;
    }
    const auto world = world_digits[0] * 10u + world_digits[1];
    const auto parsed = area_digits[0] * 100u + area_digits[1] * 10u + area_digits[2];
    if (parsed >= field::area_count) return false;
    const auto expected_world = std::min(parsed / 38u, 4u);
    if (world != expected_world) return false;
    area = parsed;
    return true;
}

bool canonical_field_entries(const content::retail::EmiArchive& archive, u32 area,
                             FieldArchiveEntries& entries) noexcept {
    if (area >= field::area_count) return false;
    FieldArchiveEntries found;
    usize matches = 0;
    const auto take = [&](usize at, bool match, const content::retail::EmiEntry*& slot, usize& index) -> bool {
        if (!match) return true;
        if (slot) return false;
        slot = &archive.entries[at];
        index = at;
        ++matches;
        return true;
    };
    for (usize at = 0; at < archive.entries.size(); ++at) {
        const auto& entry = archive.entries[at];
        if (!take(at, matches_address(entry, content::retail::usa_addresses.map), found.map, found.map_index) ||
            !take(at, matches_address(entry, content::retail::usa_addresses.cells), found.cells, found.cells_index) ||
            !take(at, matches_address(entry, content::retail::usa_addresses.actors), found.scenes,
                  found.scenes_index) ||
            !take(at, matches_address(entry, kProgram), found.module, found.module_index)) {
            return false;
        }
    }
    if (matches != 4u || !found.module || found.module->payload.size() < sizeof(u32) ||
        load_le<u32>(found.module->payload.data()) != field::first_area_module + area) {
        return false;
    }
    entries = found;
    return true;
}

bool apply_field_placement(const FieldPlacement& field, std::span<byte> original,
                           std::span<const byte> candidate) noexcept {
    if (field.width == 0 || field.height == 0 || field.area >= field::area_count) return false;
    if (original.size() != candidate.size()) return false;
    Setup setup{};
    if (!setup_region(field, std::span<const byte>(original), setup)) return false;
    try {
        const auto scenes = content::retail::parse_actors(field.scenes);
        if (!validate_module(field, scenes.actors, original, candidate, setup)) return false;
    } catch (const std::exception&) {
        return false;
    }
    if (!apply_exit_changes(original, candidate, setup.start, setup.limit, field.width, field.height)) return false;
    apply_module(original, candidate, setup);
    return true;
}

} // namespace bof3::legacy
