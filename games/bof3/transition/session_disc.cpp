#include "session_disc.hpp"

#include <bof3/types.hpp>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <utility>

namespace bof3::transition {
namespace {

bool fail(std::string& error, std::string_view message) noexcept {
    try {
        error.assign(message);
    } catch (...) {
    }
    return false;
}

void applyPayload(std::span<const std::byte> bytes, psx::DiscFile file, u32 lba, u8* raw) noexcept {
    const u32 sector = lba - file.lba;
    const usize offset = static_cast<usize>(sector) * psx::kSectorSize;
    if (offset >= bytes.size()) return;
    const usize count = std::min<usize>(psx::kSectorSize, bytes.size() - offset);
    std::memcpy(raw + psx::kSectorDataOffset, bytes.data() + offset, count);
}

bool validArchivePath(std::string_view path) noexcept {
    return !path.empty() && path.find('\0') == std::string_view::npos;
}

} // namespace

SessionDiscSource::SessionDiscSource(std::unique_ptr<psx::IDiscSource> original) : original_(std::move(original)) {}

bof3::SessionDisc SessionDiscSource::access() noexcept {
    return bof3::SessionDisc{
        .source = this,
        .read =
            [](void* source, std::string_view path, usize available, std::vector<std::byte>& out,
               std::string& error) noexcept {
                return static_cast<SessionDiscSource*>(source)->readImpl(path, available, out, error);
            },
        .replace =
            [](void* source, std::span<const bof3::SessionArchive> archives, std::string& error) noexcept {
                return static_cast<SessionDiscSource*>(source)->replaceImpl(archives, error);
            },
    };
}

void SessionDiscSource::seal() noexcept {
    sealed_ = true;
}

std::optional<psx::DiscFile> SessionDiscSource::Find(std::string_view path) {
    return original_ ? original_->Find(path) : std::nullopt;
}

std::string_view SessionDiscSource::DataSerial() const {
    return original_ ? original_->DataSerial() : std::string_view{};
}

std::optional<psx::DiscFile> SessionDiscSource::TimingExtent(std::string_view path) {
    return original_ ? original_->TimingExtent(path) : std::nullopt;
}

bool SessionDiscSource::ReadSector(u32 lba, u8* raw) {
    if (!original_) return false;
    if (state_.ranges.empty()) return original_->ReadSector(lba, raw);
    if (!original_->ReadSector(lba, raw)) return false;
    if (const auto* range = findRange(lba)) {
        const auto& replacement = state_.replacements[range->replacement];
        applyPayload(replacement.bytes, replacement.file, lba, raw);
    }
    return true;
}

std::span<const u8> SessionDiscSource::SectorView(u32 lba, std::span<u8, psx::kRawSectorSize> scratch) {
    if (!original_) return {};
    if (state_.ranges.empty()) return original_->SectorView(lba, scratch);
    const auto* range = findRange(lba);
    if (!range) return original_->SectorView(lba, scratch);

    const auto view = original_->SectorView(lba, scratch);
    if (view.size() < psx::kRawSectorSize) return view;
    if (view.data() != scratch.data()) std::memcpy(scratch.data(), view.data(), psx::kRawSectorSize);
    const auto& replacement = state_.replacements[range->replacement];
    applyPayload(replacement.bytes, replacement.file, lba, scratch.data());
    return scratch;
}

void SessionDiscSource::BindSlotLbas(std::span<const u32> slot_lbas) {
    if (original_) original_->BindSlotLbas(slot_lbas);
}

std::filesystem::path SessionDiscSource::Cue() const {
    return original_ ? original_->Cue() : std::filesystem::path{};
}

u32 SessionDiscSource::TotalSectors() const {
    return original_ ? original_->TotalSectors() : 0U;
}

psx::DiscCacheStats SessionDiscSource::CacheStats() const {
    return original_ ? original_->CacheStats() : psx::DiscCacheStats{};
}

std::string SessionDiscSource::Describe() const {
    return original_ ? original_->Describe() : std::string{};
}

const SessionDiscSource::SectorRange* SessionDiscSource::findRange(u32 lba) const noexcept {
    const auto next = std::ranges::upper_bound(state_.ranges, lba, {}, &SectorRange::lba);
    if (next == state_.ranges.begin()) return nullptr;
    const auto& range = *std::prev(next);
    return lba - range.lba < range.sectors ? &range : nullptr;
}

bool SessionDiscSource::matches(std::span<const bof3::SessionArchive> archives) const {
    if (archives.size() != state_.replacements.size()) return false;
    if (archives.empty()) return true;

    // Compare by normalized path, independent of the order in which packs were selected.
    std::vector<bool> matched(archives.size());
    const auto& slots = state_.replacements;
    for (const auto& archive : archives) {
        const auto path = psx::NormalizeDiscPath(archive.path);
        const auto it = std::ranges::lower_bound(slots, path, {}, &Replacement::path);
        if (it == slots.end() || it->path != path) return false;
        const auto index = static_cast<usize>(it - slots.begin());
        if (matched[index] || !std::ranges::equal(it->bytes, archive.bytes)) return false;
        matched[index] = true;
    }
    return true;
}

// Typed field setup validation reads SLUS_004.22 through this callback. Always serve the
// immutable original source, never replacement sectors or payloads.
bool SessionDiscSource::readImpl(std::string_view path, usize available, std::vector<std::byte>& out,
                                 std::string& error) noexcept {
    try {
        out.clear();
        if (!original_) return fail(error, "session disc has no original source");
        const auto file = original_->Find(path);
        if (!file) return fail(error, "disc file not found");
        if (file->size > available) return fail(error, "staged archive size budget exceeded");

        auto bytes = original_->ReadFile(path);
        if (!bytes) return fail(error, "failed to read original disc file");
        if (bytes->size() != file->size) return fail(error, "disc read returned incomplete file");

        out.resize(bytes->size());
        if (!out.empty()) std::memcpy(out.data(), bytes->data(), out.size());
        error.clear();
        return true;
    } catch (...) {
        out.clear();
        return fail(error, "session disc read failed");
    }
}

bool SessionDiscSource::replaceImpl(std::span<const bof3::SessionArchive> archives, std::string& error) noexcept {
    try {
        if (matches(archives)) {
            error.clear();
            return true;
        }
        if (sealed_) return fail(error, "restart to change campaign archives");
        if (!original_) return fail(error, "session disc has no original source");

        State next;
        next.replacements.reserve(archives.size());
        usize available = SessionDisc::default_budget;
        for (const auto& archive : archives) {
            if (!validArchivePath(archive.path)) return fail(error, "invalid replacement archive path");
            if (archive.bytes.size() > available) return fail(error, "replacement archive budget exceeded");
            available -= archive.bytes.size();
            if (!archive.bytes.empty() && archive.bytes.data() == nullptr)
                return fail(error, "replacement archive has no data");

            auto path = psx::NormalizeDiscPath(archive.path);
            if (path.empty() || !path.ends_with(".EMI"))
                return fail(error, "only original .emi archives can be replaced");

            const auto file = original_->Find(path);
            if (!file) return fail(error, "replacement archive is not on the disc");
            if (file->size != archive.bytes.size())
                return fail(error, "replacement archive size does not match original .emi");

            const u64 sectors = (static_cast<u64>(file->size) + psx::kSectorSize - 1U) / psx::kSectorSize;
            if (file->size != 0U && static_cast<u64>(file->lba) + sectors - 1U > std::numeric_limits<u32>::max())
                return fail(error, "replacement archive sector layout exceeds disc address range");

            next.replacements.push_back(
                {std::move(path), std::vector<std::byte>(archive.bytes.begin(), archive.bytes.end()), *file});
        }

        std::sort(next.replacements.begin(), next.replacements.end(),
                  [](const Replacement& left, const Replacement& right) { return left.path < right.path; });
        for (usize i = 1; i < next.replacements.size(); ++i) {
            if (next.replacements[i - 1].path == next.replacements[i].path)
                return fail(error, "duplicate replacement archive path");
        }

        next.ranges.reserve(next.replacements.size());
        for (usize i = 0; i < next.replacements.size(); ++i) {
            const auto& replacement = next.replacements[i];
            if (replacement.file.size == 0U) continue;
            const auto sectors = (static_cast<u64>(replacement.file.size) + psx::kSectorSize - 1U) / psx::kSectorSize;
            next.ranges.push_back({replacement.file.lba, static_cast<u32>(sectors), i});
        }
        std::sort(next.ranges.begin(), next.ranges.end(),
                  [](const SectorRange& left, const SectorRange& right) { return left.lba < right.lba; });
        for (usize i = 1; i < next.ranges.size(); ++i) {
            const auto previousEnd = static_cast<u64>(next.ranges[i - 1].lba) + next.ranges[i - 1].sectors;
            if (previousEnd > next.ranges[i].lba) return fail(error, "replacement archive sectors overlap");
        }

        state_.replacements.swap(next.replacements);
        state_.ranges.swap(next.ranges);
        error.clear();
        return true;
    } catch (...) {
        return fail(error, "session disc replacement failed");
    }
}

} // namespace bof3::transition
