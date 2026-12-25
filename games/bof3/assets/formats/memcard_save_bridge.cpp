#include <bof3/assets/formats/memcard_save_bridge.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <stdexcept>

namespace bof3::assets::formats {
namespace {

struct ClassicSlotMeta {
    u32 first_slot = 0U;
    u32 block_count = 0U;
    u32 declared_size = 0U;
    std::string filename;
};

std::vector<std::byte> EncodeClassicMeta(const MemCardSaveEntry& entry) {
    std::vector<std::byte> out;
    core::AppendLe(out, entry.first_slot);
    core::AppendLe(out, static_cast<u32>(entry.blocks.size()));
    core::AppendLe(out, entry.declared_size);
    core::AppendLe(out, static_cast<u32>(entry.filename.size()));
    const auto raw = std::as_bytes(std::span{entry.filename.data(), entry.filename.size()});
    out.insert(out.end(), raw.begin(), raw.end());
    return out;
}

std::optional<ClassicSlotMeta> DecodeClassicMeta(std::span<const std::byte> data) {
    core::ByteReader reader{data};
    const auto first_slot = reader.Le<u32>();
    const auto block_count = reader.Le<u32>();
    const auto declared_size = reader.Le<u32>();
    const auto name_len = reader.Le<u32>();
    if (!first_slot || !block_count || !declared_size || !name_len) return std::nullopt;
    const auto name_bytes = reader.Take(static_cast<usize>(*name_len));
    if (!name_bytes) return std::nullopt;
    return ClassicSlotMeta{
        .first_slot = *first_slot,
        .block_count = *block_count,
        .declared_size = *declared_size,
        .filename = std::string{reinterpret_cast<const char*>(name_bytes->data()), name_bytes->size()},
    };
}

std::string DeriveCardFilename(const io::SaveSlotRecord& slot, const std::optional<ClassicSlotMeta>& meta) {
    if (meta && !meta->filename.empty() && meta->filename.size() <= kMemcardSlotNameBytes) {
        return meta->filename;
    }
    const usize copy_len = std::min(slot.id.size(), kMemcardSlotNameBytes);
    return copy_len > 0U ? slot.id.substr(0U, copy_len) : std::string{"BASLUS-00000SAVE"};
}

} // namespace

std::expected<io::SaveArchive, std::string> ImportMemcardToArchive(std::span<const std::byte> card,
                                                                   std::string_view profile_id) {
    if (!ValidateMemcard(card)) {
        return std::unexpected("memory card image failed header, checksum, or directory validation");
    }
    std::vector<MemCardSaveEntry> saves;
    try {
        saves = ListMemcardSaves(card);
    } catch (const std::exception& ex) {
        return std::unexpected(std::string{"failed to read memory card saves: "} + ex.what());
    }

    io::SaveArchive archive;
    archive.schema_version = io::kSaveArchiveSchemaVersion;
    archive.profile_id.assign(profile_id);
    archive.slots.reserve(saves.size());

    for (MemCardSaveEntry& entry : saves) {
        io::SaveSlotRecord slot;
        slot.id = entry.filename.empty() ? ("slot-" + std::to_string(entry.first_slot)) : entry.filename;
        slot.title = slot.id;
        slot.format_version = io::kSaveArchiveSchemaVersion;
        slot.payload = std::move(entry.data);
        slot.UpsertSection({
            .kind = io::SectionKind::ClassicImport,
            .schema_version = kMemCardClassicSectionSchema,
            .namespace_id = std::string{kMemCardClassicSectionNamespace},
            .data = EncodeClassicMeta(entry),
        });
        archive.slots.push_back(std::move(slot));
    }
    return archive;
}

std::expected<std::vector<std::byte>, std::string> ExportArchiveToMemcard(const io::SaveArchive& archive) {
    usize total_blocks = 0U;
    for (const io::SaveSlotRecord& slot : archive.slots) {
        if (slot.payload.size() > kMemcardMaxSaveBytes) {
            return std::unexpected("save slot '" + slot.id + "' exceeds PS1 15-block capacity (122880 bytes)");
        }
        const usize need =
            slot.payload.empty() ? 1U : ((slot.payload.size() + kMemcardBlockSize - 1U) / kMemcardBlockSize);
        total_blocks += need;
    }
    if (total_blocks > kMemcardSlotCount) {
        return std::unexpected("archive requires " + std::to_string(total_blocks) +
                               " blocks, exceeding PS1 15-slot memory card capacity");
    }

    std::vector<std::byte> card = MakeBlankMemcard();
    try {
        for (const io::SaveSlotRecord& slot : archive.slots) {
            const io::SaveSection* classic =
                slot.FindSection(kMemCardClassicSectionNamespace, io::SectionKind::ClassicImport);
            const auto meta = classic != nullptr ? DecodeClassicMeta(classic->data) : std::nullopt;
            const std::string filename = DeriveCardFilename(slot, meta);
            const u32 preferred =
                (meta && meta->first_slot >= 1U && meta->first_slot <= static_cast<u32>(kMemcardSlotCount))
                    ? meta->first_slot
                    : 0U;
            (void)WriteMemcardSave(card, filename, slot.payload, preferred);
        }
    } catch (const std::exception& ex) {
        return std::unexpected(std::string{"failed to export archive to memory card: "} + ex.what());
    }

    if (!ValidateMemcard(card)) {
        return std::unexpected("exported memory card image failed validation");
    }
    return card;
}

} // namespace bof3::assets::formats
