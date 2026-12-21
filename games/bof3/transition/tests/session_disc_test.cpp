#include <bof3/types.hpp>

#include "session_disc.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr bof3::usize kTotalSectors = 16U;
constexpr bof3::usize kBoundarySize = psx::kSectorSize * 2U + 137U;

class MemoryDisc final : public psx::IDiscSource {
public:
    explicit MemoryDisc(bool scratch_backed = false)
        : raw_(kTotalSectors * psx::kRawSectorSize), scratch_backed_(scratch_backed) {
        for (bof3::usize i = 0; i < raw_.size(); ++i) {
            const auto lba = i / psx::kRawSectorSize;
            const auto offset = i % psx::kRawSectorSize;
            raw_[i] = static_cast<bof3::u8>((lba * 29U + offset * 7U + 0x31U) & 0xFFU);
        }
        files_.push_back({"SYSTEM.CNF", {0U, 123U}});
        files_.push_back({"BIN/OTHER.BIN", {1U, psx::kSectorSize}});
        files_.push_back({"BIN/ETC/GAME/00.EMI", {2U, static_cast<bof3::u32>(kBoundarySize)}});
        files_.push_back({"BIN/ETC/GAME/01.EMI", {6U, psx::kSectorSize}});
        files_.push_back({"BIN/OVERLAP/A.EMI", {8U, psx::kSectorSize * 2U}});
        files_.push_back({"BIN/OVERLAP/B.EMI", {9U, psx::kSectorSize}});
        files_.push_back({"SLUS_004.22", {10U, 3000U}});
        files_.push_back({"BIN/HUGE.EMI", {12U, 0x10000001U}});
    }

    std::optional<psx::DiscFile> Find(std::string_view path) override {
        const auto normalized = psx::NormalizeDiscPath(path);
        for (const auto& entry : files_) {
            if (entry.path == normalized) return entry.file;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::string_view DataSerial() const override { return "TEST0001"; }

    std::optional<psx::DiscFile> TimingExtent(std::string_view path) override { return Find(path); }

    bool ReadSector(bof3::u32 lba, bof3::u8* raw) override {
        ++read_calls;
        if (lba >= kTotalSectors || raw == nullptr) return false;
        std::memcpy(raw, raw_.data() + static_cast<bof3::usize>(lba) * psx::kRawSectorSize, psx::kRawSectorSize);
        return true;
    }

    std::span<const bof3::u8> SectorView(bof3::u32 lba, std::span<bof3::u8, psx::kRawSectorSize> scratch) override {
        ++view_calls;
        if (lba >= kTotalSectors) return {};
        const auto sector = rawSector(lba);
        if (!scratch_backed_) return sector;
        std::memcpy(scratch.data(), sector.data(), psx::kRawSectorSize);
        return {scratch.data(), psx::kRawSectorSize};
    }

    void BindSlotLbas(std::span<const bof3::u32> slot_lbas) override {
        ++bind_calls;
        bound_lba = slot_lbas.empty() ? 0U : slot_lbas.front();
    }

    [[nodiscard]] std::filesystem::path Cue() const override { return "/tmp/session_disc_test.cue"; }
    [[nodiscard]] bof3::u32 TotalSectors() const override { return static_cast<bof3::u32>(kTotalSectors); }
    [[nodiscard]] psx::DiscCacheStats CacheStats() const override { return {.hits = 17U, .misses = 3U}; }
    [[nodiscard]] std::string Describe() const override { return "memory disc"; }

    [[nodiscard]] std::span<const bof3::u8> rawSector(bof3::u32 lba) const {
        return {raw_.data() + static_cast<bof3::usize>(lba) * psx::kRawSectorSize, psx::kRawSectorSize};
    }

    [[nodiscard]] std::vector<std::vector<bof3::u8>> snapshot() const {
        std::vector<std::vector<bof3::u8>> result;
        result.reserve(kTotalSectors);
        for (bof3::u32 lba = 0; lba < kTotalSectors; ++lba) {
            const auto sector = rawSector(lba);
            result.emplace_back(sector.begin(), sector.end());
        }
        return result;
    }

    bof3::usize read_calls{};
    bof3::usize view_calls{};
    bof3::usize bind_calls{};
    bof3::u32 bound_lba{};

private:
    struct Entry {
        std::string path;
        psx::DiscFile file;
    };

    std::vector<bof3::u8> raw_;
    std::vector<Entry> files_;
    bool scratch_backed_{false};
};

std::vector<std::byte> originalBytes(MemoryDisc& disc, std::string_view path) {
    const auto data = disc.ReadFile(path);
    if (!data) return {};
    std::vector<std::byte> out(data->size());
    if (!out.empty()) std::memcpy(out.data(), data->data(), out.size());
    return out;
}

std::vector<std::byte> pattern(bof3::usize size, bof3::u32 seed) {
    std::vector<std::byte> out(size);
    for (bof3::usize i = 0; i < size; ++i) out[i] = static_cast<std::byte>((i * 11U + seed) & 0xFFU);
    return out;
}

std::array<bof3::u8, psx::kRawSectorSize> patchedSector(const std::vector<std::vector<bof3::u8>>& original_raw,
                                                        bof3::u32 lba, bof3::u32 archive_lba,
                                                        std::span<const std::byte> replacement) {
    std::array<bof3::u8, psx::kRawSectorSize> expected{};
    std::memcpy(expected.data(), original_raw[lba].data(), psx::kRawSectorSize);
    const auto offset = static_cast<bof3::usize>(lba - archive_lba) * psx::kSectorSize;
    if (offset >= replacement.size()) return expected;
    const auto count = std::min<bof3::usize>(psx::kSectorSize, replacement.size() - offset);
    std::memcpy(expected.data() + psx::kSectorDataOffset, replacement.data() + offset, count);
    return expected;
}

bool verify_replaced(psx::IDiscSource& disc, const std::vector<std::vector<bof3::u8>>& original_raw, bof3::u32 lba,
                     bof3::u32 size, std::span<const std::byte> replacement) {
    const auto sectors = (static_cast<bof3::usize>(size) + psx::kSectorSize - 1U) / psx::kSectorSize;
    for (bof3::usize sector = 0; sector < sectors; ++sector) {
        const auto current_lba = lba + static_cast<bof3::u32>(sector);
        const auto expected = patchedSector(original_raw, current_lba, lba, replacement);
        std::array<bof3::u8, psx::kRawSectorSize> from_read{};
        if (!disc.ReadSector(current_lba, from_read.data())) return false;
        std::array<bof3::u8, psx::kRawSectorSize> from_view{};
        const auto view = disc.SectorView(current_lba, from_view);
        if (view.size() != psx::kRawSectorSize) return false;
        if (std::memcmp(from_read.data(), expected.data(), psx::kRawSectorSize) != 0) return false;
        if (std::memcmp(view.data(), expected.data(), psx::kRawSectorSize) != 0) return false;
    }
    return true;
}

bool verify_original_sectors(psx::IDiscSource& disc, const std::vector<std::vector<bof3::u8>>& original_raw) {
    for (bof3::u32 lba = 0; lba < kTotalSectors; ++lba) {
        std::array<bof3::u8, psx::kRawSectorSize> raw{};
        if (!disc.ReadSector(lba, raw.data())) return false;
        if (std::memcmp(raw.data(), original_raw[lba].data(), psx::kRawSectorSize) != 0) return false;
    }
    return true;
}

bool verify_restored_range(psx::IDiscSource& disc, const std::vector<std::vector<bof3::u8>>& original_raw,
                           bof3::u32 first_lba, bof3::u32 sector_count) {
    for (bof3::u32 i = 0; i < sector_count; ++i) {
        const auto lba = first_lba + i;
        std::array<bof3::u8, psx::kRawSectorSize> raw{};
        if (!disc.ReadSector(lba, raw.data())) return false;
        if (std::memcmp(raw.data(), original_raw[lba].data(), psx::kRawSectorSize) != 0) return false;
    }
    return true;
}

} // namespace

bof3::i32 verify_session_disc() {
    auto source = std::make_unique<MemoryDisc>();
    auto* memory = source.get();
    const auto original_raw = memory->snapshot();
    const auto original_a = originalBytes(*memory, "BIN/ETC/GAME/00.EMI");
    const auto original_b = originalBytes(*memory, "BIN/ETC/GAME/01.EMI");
    const auto original_other = originalBytes(*memory, "BIN/OTHER.BIN");
    const auto original_executable = originalBytes(*memory, "SLUS_004.22");

    bof3::transition::SessionDiscSource disc(std::move(source));
    auto media = disc.access();
    const auto check = [](bool condition, const char* message) {
        if (!condition) std::cerr << "session disc test: " << message << '\n';
        return condition;
    };

    if (!check(!original_executable.empty() && original_executable.size() == 3000U, "original executable bytes"))
        return 1;
    if (!check(media.source == &disc && media.read && media.replace, "access callbacks")) return 1;
    if (!check(disc.Find("bin/etc/game/00.emi").has_value(), "Find delegation")) return 1;
    if (!check(disc.TimingExtent("BIN/OTHER.BIN").has_value(), "TimingExtent delegation")) return 1;
    if (!check(disc.DataSerial() == "TEST0001", "DataSerial delegation")) return 1;
    if (!check(disc.TotalSectors() == kTotalSectors, "TotalSectors delegation")) return 1;
    if (!check(disc.Cue() == std::filesystem::path("/tmp/session_disc_test.cue"), "Cue delegation")) return 1;
    const auto stats = disc.CacheStats();
    if (!check(stats.hits == 17U && stats.misses == 3U, "CacheStats delegation")) return 1;
    if (!check(disc.Describe() == "memory disc", "Describe delegation")) return 1;
    const bof3::u32 slots[]{33U, 44U};
    disc.BindSlotLbas(slots);
    if (!check(memory->bind_calls == 1U && memory->bound_lba == 33U, "BindSlotLbas delegation")) return 1;

    std::vector<std::byte> out;
    std::string error;
    const auto before_budget = memory->read_calls;
    if (!check(!media.read(media.source, "BIN/ETC/GAME/00.EMI", 1U, out, error) && memory->read_calls == before_budget,
               "budget rejects before sector reads"))
        return 1;
    if (!check(media.read(media.source, "BIN/ETC/GAME/00.EMI", media.byte_budget, out, error), "read original"))
        return 1;
    if (!check(out == original_a, "read original bytes")) return 1;
    const auto before_executable_reads = memory->read_calls;
    if (!check(!media.read(media.source, "SLUS_004.22", 2999U, out, error) &&
                   memory->read_calls == before_executable_reads,
               "executable budget rejects before sector reads"))
        return 1;
    if (!check(media.read(media.source, "SLUS_004.22", media.byte_budget, out, error) && out == original_executable,
               "read immutable executable"))
        return 1;
    if (!check(!media.read(media.source, "BIN/MISSING.EMI", media.byte_budget, out, error) && out.empty() &&
                   !error.empty(),
               "read missing"))
        return 1;
    if (!check(!media.read(media.source, "BIN/HUGE.EMI", media.byte_budget, out, error) && out.empty() &&
                   !error.empty(),
               "read bound"))
        return 1;

    std::array<bof3::u8, psx::kRawSectorSize> scratch{};
    const auto before_reads = memory->read_calls;
    const auto before_views = memory->view_calls;
    const auto empty_view = disc.SectorView(1U, scratch);
    if (!check(memory->view_calls == before_views + 1U && empty_view.data() == memory->rawSector(1U).data(),
               "empty view passthrough"))
        return 1;
    std::array<bof3::u8, psx::kRawSectorSize> read_raw{};
    if (!check(disc.ReadSector(1U, read_raw.data()) && memory->read_calls == before_reads + 1U &&
                   std::memcmp(read_raw.data(), original_raw[1].data(), psx::kRawSectorSize) == 0,
               "empty read passthrough"))
        return 1;

    const auto replacement_a = pattern(kBoundarySize, 0x5AU);
    auto replacement_a_changed = replacement_a;
    replacement_a_changed[2000] = static_cast<std::byte>(std::to_integer<bof3::u32>(replacement_a_changed[2000]) ^ 1U);
    const auto replacement_b = pattern(psx::kSectorSize, 0xA7U);
    const auto make_archive = [](std::string_view path, const std::vector<std::byte>& bytes) {
        return bof3::SessionArchive{path, std::span<const std::byte>(bytes)};
    };
    const auto archive_a = make_archive("bin/etc/game/00.emi", replacement_a);
    const auto archive_b = make_archive("BIN/ETC/GAME/01.EMI", replacement_b);

    if (!check(media.replace(media.source, std::span(&archive_a, 1), error), "replace boundary archive")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a),
               "boundary payload and raw preservation"))
        return 1;
    if (!check(std::memcmp(memory->rawSector(2U).data(), original_raw[2].data(), psx::kRawSectorSize) == 0,
               "original source isolation"))
        return 1;
    if (!check(media.read(media.source, "SLUS_004.22", media.byte_budget, out, error) && out == original_executable,
               "immutable executable read after replace"))
        return 1;
    std::array<bof3::u8, psx::kRawSectorSize> executable_sector{};
    if (!check(disc.ReadSector(10U, executable_sector.data()) &&
                   std::memcmp(executable_sector.data(), original_raw[10].data(), psx::kRawSectorSize) == 0,
               "immutable executable sectors after replace"))
        return 1;
    const auto executable_archive = make_archive("SLUS_004.22", replacement_b);
    if (!check(!media.replace(media.source, std::span(&executable_archive, 1), error), "reject executable replacement"))
        return 1;
    if (!check(media.read(media.source, "BIN/ETC/GAME/00.EMI", media.byte_budget, out, error) && out == original_a,
               "read remains original after replace"))
        return 1;

    const auto hit_reads = memory->read_calls;
    if (!check(disc.ReadSector(2U, read_raw.data()) && memory->read_calls == hit_reads + 1U, "hit read delegation"))
        return 1;
    const auto hit_views = memory->view_calls;
    const auto hit_view = disc.SectorView(3U, scratch);
    if (!check(memory->view_calls == hit_views + 1U && hit_view.data() == scratch.data(), "hit view scratch")) return 1;
    const auto miss_view = disc.SectorView(1U, scratch);
    if (!check(miss_view.data() == memory->rawSector(1U).data() &&
                   std::memcmp(miss_view.data(), original_raw[1].data(), psx::kRawSectorSize) == 0,
               "miss view zero copy"))
        return 1;

    std::vector<std::byte> wrong_size(kBoundarySize + 1U, std::byte{0x11});
    const auto wrong_archive = make_archive("BIN/ETC/GAME/00.EMI", wrong_size);
    const auto empty_path_archive = make_archive("", replacement_a);
    const auto non_emi = pattern(123U, 0x22U);
    const auto non_emi_archive = make_archive("SYSTEM.CNF", non_emi);
    const auto duplicate_archives = std::array{archive_a, make_archive("bin/etc/game/00.emi", replacement_a)};
    const auto overlap_a = pattern(psx::kSectorSize * 2U, 0x33U);
    const auto overlap_b = pattern(psx::kSectorSize, 0x44U);
    const auto overlap_archives =
        std::array{make_archive("BIN/OVERLAP/A.EMI", overlap_a), make_archive("BIN/OVERLAP/B.EMI", overlap_b)};
    const auto missing = make_archive("BIN/MISSING.EMI", replacement_a);

    if (!check(!media.replace(media.source, std::span(&missing, 1), error) && !error.empty(), "reject missing"))
        return 1;
    if (!check(!media.replace(media.source, std::span(&wrong_archive, 1), error), "reject wrong size")) return 1;
    if (!check(!media.replace(media.source, std::span(&empty_path_archive, 1), error), "reject empty path")) return 1;
    if (!check(!media.replace(media.source, std::span(&non_emi_archive, 1), error), "reject non-emi")) return 1;
    if (!check(!media.replace(media.source, duplicate_archives, error), "reject duplicate")) return 1;
    if (!check(!media.replace(media.source, overlap_archives, error), "reject overlap")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a),
               "rejection keeps active set"))
        return 1;

    const auto atomic_set = std::array{archive_b, missing};
    if (!check(!media.replace(media.source, atomic_set, error), "reject atomic mixed set")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a),
               "atomic rejection isolation"))
        return 1;
    std::array<bof3::u8, psx::kRawSectorSize> other_after_reject{};
    if (!check(disc.ReadSector(6U, other_after_reject.data()) &&
                   std::memcmp(other_after_reject.data(), original_raw[6].data(), psx::kRawSectorSize) == 0,
               "atomic rejection other archive"))
        return 1;
    if (!check(memory->read_calls > 0U && media.read(media.source, "BIN/OTHER.BIN", media.byte_budget, out, error) &&
                   out == original_other,
               "other file unchanged"))
        return 1;

    if (!check(media.replace(media.source, std::span(&archive_b, 1), error), "retire first archive")) return 1;
    if (!check(verify_restored_range(disc, original_raw, 2U, 3U), "retired archive restored")) return 1;
    if (!check(verify_replaced(disc, original_raw, 6U, psx::kSectorSize, replacement_b), "second archive active"))
        return 1;

    if (!check(media.replace(media.source, {}, error), "restore empty set")) return 1;
    if (!check(verify_original_sectors(disc, original_raw), "empty set restores original")) return 1;

    const auto active_set = std::array{archive_a, archive_b};
    if (!check(media.replace(media.source, active_set, error), "replace full set before seal")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a) &&
                   verify_replaced(disc, original_raw, 6U, psx::kSectorSize, replacement_b),
               "full set active"))
        return 1;

    disc.seal();
    const auto sealed_reload = std::array{archive_b, archive_a};
    if (!check(media.replace(media.source, sealed_reload, error), "sealed identical reload")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a),
               "sealed reload unchanged"))
        return 1;

    const auto changed_archive = make_archive("BIN/ETC/GAME/00.EMI", replacement_a_changed);
    const auto changed_set = std::array{changed_archive, archive_b};
    if (!check(!media.replace(media.source, changed_set, error), "sealed changed rejection")) return 1;
    if (!check(error.find("restart") != std::string::npos, "sealed restart message")) return 1;
    if (!check(verify_replaced(disc, original_raw, 2U, static_cast<bof3::u32>(kBoundarySize), replacement_a),
               "sealed rejection preserves active set"))
        return 1;

    if (!check(!media.replace(media.source, std::span(&archive_a, 1), error), "sealed changed set rejection")) return 1;
    if (!check(!media.replace(media.source, {}, error), "sealed clear rejection")) return 1;
    if (!check(media.replace(media.source, active_set, error), "sealed identical retry")) return 1;
    if (!check(media.read(media.source, "BIN/ETC/GAME/01.EMI", media.byte_budget, out, error) && out == original_b,
               "sealed read original"))
        return 1;
    if (!check(verify_original_sectors(*memory, original_raw), "source raw bytes untouched")) return 1;

    {
        auto scratch_source = std::make_unique<MemoryDisc>(true);
        auto* scratch_memory = scratch_source.get();
        const auto scratch_original = scratch_memory->snapshot();
        bof3::transition::SessionDiscSource scratch_disc(std::move(scratch_source));
        auto scratch_media = scratch_disc.access();
        const auto owned_pattern = pattern(kBoundarySize, 0xC3U);

        {
            auto published = owned_pattern;
            const auto published_archive = make_archive("bin/etc/game/00.emi", published);
            if (!check(scratch_media.replace(scratch_media.source, std::span(&published_archive, 1), error),
                       "ownership replace"))
                return 1;
            std::fill(published.begin(), published.end(), std::byte{0xEE});
        }

        std::array<bof3::u8, psx::kRawSectorSize> scratch{};
        const auto patched2 = patchedSector(scratch_original, 2U, 2U, owned_pattern);
        const auto patched3 = patchedSector(scratch_original, 3U, 2U, owned_pattern);
        const auto patched4 = patchedSector(scratch_original, 4U, 2U, owned_pattern);

        const auto view2 = scratch_disc.SectorView(2U, scratch);
        if (!check(view2.data() == scratch.data() &&
                       std::memcmp(view2.data(), patched2.data(), psx::kRawSectorSize) == 0,
                   "scratch view patched full"))
            return 1;

        // Both views share the caller scratch; the next call must overwrite stale payload bytes.
        const auto view1 = scratch_disc.SectorView(1U, scratch);
        if (!check(view1.data() == scratch.data() &&
                       std::memcmp(view1.data(), scratch_original[1].data(), psx::kRawSectorSize) == 0 &&
                       std::memcmp(view2.data(), scratch_original[1].data(), psx::kRawSectorSize) == 0,
                   "scratch view unpatched invalidates previous"))
            return 1;

        std::array<bof3::u8, psx::kRawSectorSize> read_raw{};
        read_raw.fill(0xEEU);
        if (!check(scratch_disc.ReadSector(3U, read_raw.data()) &&
                       std::memcmp(read_raw.data(), patched3.data(), psx::kRawSectorSize) == 0,
                   "read sector patched full"))
            return 1;

        read_raw.fill(0xEEU);
        if (!check(scratch_disc.ReadSector(1U, read_raw.data()) &&
                       std::memcmp(read_raw.data(), scratch_original[1].data(), psx::kRawSectorSize) == 0,
                   "read sector unpatched clears stale"))
            return 1;

        const auto view4 = scratch_disc.SectorView(4U, scratch);
        if (!check(view4.data() == scratch.data() &&
                       std::memcmp(view4.data(), patched4.data(), psx::kRawSectorSize) == 0,
                   "scratch view patched partial final"))
            return 1;

        read_raw.fill(0xEEU);
        if (!check(scratch_disc.ReadSector(4U, read_raw.data()) &&
                       std::memcmp(read_raw.data(), patched4.data(), psx::kRawSectorSize) == 0,
                   "read sector patched partial final"))
            return 1;

        const auto view5 = scratch_disc.SectorView(5U, scratch);
        if (!check(view5.data() == scratch.data() &&
                       std::memcmp(view5.data(), scratch_original[5].data(), psx::kRawSectorSize) == 0,
                   "scratch view unpatched after partial"))
            return 1;

        const auto view2_again = scratch_disc.SectorView(2U, scratch);
        if (!check(view2_again.data() == scratch.data() &&
                       std::memcmp(view2_again.data(), patched2.data(), psx::kRawSectorSize) == 0,
                   "scratch view patched after unpatched"))
            return 1;

        if (!check(verify_replaced(scratch_disc, scratch_original, 2U, static_cast<bof3::u32>(kBoundarySize),
                                   owned_pattern),
                   "owned payload survives source mutation and destruction"))
            return 1;
        if (!check(verify_restored_range(scratch_disc, scratch_original, 0U, 2U) &&
                       verify_restored_range(scratch_disc, scratch_original, 5U,
                                             static_cast<bof3::u32>(kTotalSectors - 5U)),
                   "unpatched sectors remain original"))
            return 1;
        const auto source_sector = scratch_memory->rawSector(2U);
        if (!check(std::memcmp(source_sector.data(), scratch_original[2].data(), psx::kRawSectorSize) == 0,
                   "scratch source original isolation"))
            return 1;

        scratch_disc.seal();
        {
            auto fresh = owned_pattern;
            const auto fresh_archive = make_archive("BIN/ETC/GAME/00.EMI", fresh);
            if (!check(scratch_media.replace(scratch_media.source, std::span(&fresh_archive, 1), error),
                       "sealed owned reload no-op"))
                return 1;
            std::fill(fresh.begin(), fresh.end(), std::byte{0x99});
        }
        if (!check(verify_replaced(scratch_disc, scratch_original, 2U, static_cast<bof3::u32>(kBoundarySize),
                                   owned_pattern),
                   "sealed no-op preserves owned payload"))
            return 1;

        auto changed = owned_pattern;
        changed[10] = static_cast<std::byte>(std::to_integer<bof3::u32>(changed[10]) ^ 1U);
        const auto changed_archive = make_archive("BIN/ETC/GAME/00.EMI", changed);
        if (!check(!scratch_media.replace(scratch_media.source, std::span(&changed_archive, 1), error) &&
                       error.find("restart") != std::string::npos,
                   "sealed owned changed reject"))
            return 1;
        if (!check(!scratch_media.replace(scratch_media.source, {}, error), "sealed owned clear reject")) return 1;
        if (!check(verify_replaced(scratch_disc, scratch_original, 2U, static_cast<bof3::u32>(kBoundarySize),
                                   owned_pattern),
                   "sealed rejection preserves owned payload"))
            return 1;
    }

    return 0;
}
