#include <content/retail/memcard_save_bridge.hpp>
#include <foundation/base/bytes.hpp>

#include <algorithm>
#include <stdexcept>

namespace content::retail {
namespace {

struct LegacySlotMeta {
    u32 first_slot = 0U;
    u32 block_count = 0U;
    u32 declared_size = 0U;
    std::string filename;
};

std::vector<std::byte> encode_legacy_meta(const MemCardSaveEntry& entry) {
    std::vector<std::byte> out;
    foundation::base::append_le(out, entry.first_slot);
    foundation::base::append_le(out, static_cast<u32>(entry.blocks.size()));
    foundation::base::append_le(out, entry.declared_size);
    foundation::base::append_le(out, static_cast<u32>(entry.filename.size()));
    const auto raw = std::as_bytes(std::span{entry.filename.data(), entry.filename.size()});
    out.insert(out.end(), raw.begin(), raw.end());
    return out;
}

std::optional<LegacySlotMeta> decode_legacy_meta(std::span<const std::byte> data) {
    foundation::base::byte_reader reader{data};
    const auto first_slot = reader.le<u32>();
    const auto block_count = reader.le<u32>();
    const auto declared_size = reader.le<u32>();
    const auto name_len = reader.le<u32>();
    if (!first_slot || !block_count || !declared_size || !name_len) return std::nullopt;
    const auto name_bytes = reader.take(static_cast<usize>(*name_len));
    if (!name_bytes) return std::nullopt;
    return LegacySlotMeta{
        .first_slot = *first_slot,
        .block_count = *block_count,
        .declared_size = *declared_size,
        .filename = std::string{reinterpret_cast<const char*>(name_bytes->data()), name_bytes->size()},
    };
}

std::string derive_card_filename(const foundation::io::SaveSlotRecord& slot,
                                 const std::optional<LegacySlotMeta>& meta) {
    if (meta && !meta->filename.empty() && meta->filename.size() <= memcard_slot_name_bytes) {
        return meta->filename;
    }
    const usize copy_len = std::min(slot.id.size(), memcard_slot_name_bytes);
    return copy_len > 0U ? slot.id.substr(0U, copy_len) : std::string{"BASLUS-00000SAVE"};
}

} // namespace

std::expected<foundation::io::SaveArchive, std::string> import_memcard_to_archive(std::span<const std::byte> card,
                                                                                  std::string_view profile_id) {
    if (!validate_memcard(card)) {
        return std::unexpected("memory card image failed header, checksum, or directory validation");
    }
    std::vector<MemCardSaveEntry> saves;
    try {
        saves = list_memcard_saves(card);
    } catch (const std::exception& ex) {
        return std::unexpected(std::string{"failed to read memory card saves: "} + ex.what());
    }

    foundation::io::SaveArchive archive;
    archive.schema_version = foundation::io::kSaveArchiveSchemaVersion;
    archive.profile_id.assign(profile_id);
    archive.slots.reserve(saves.size());

    for (MemCardSaveEntry& entry : saves) {
        foundation::io::SaveSlotRecord slot;
        slot.id = entry.filename.empty() ? ("slot-" + std::to_string(entry.first_slot)) : entry.filename;
        slot.title = slot.id;
        slot.format_version = foundation::io::kSaveArchiveSchemaVersion;
        slot.payload = std::move(entry.data);
        slot.upsert_section({
            .kind = foundation::io::SectionKind::LegacyImport,
            .schema_version = kMemCardLegacySectionSchema,
            .namespace_id = std::string{kMemCardLegacySectionNamespace},
            .data = encode_legacy_meta(entry),
        });
        archive.slots.push_back(std::move(slot));
    }
    return archive;
}

std::expected<std::vector<std::byte>, std::string>
export_archive_to_memcard(const foundation::io::SaveArchive& archive) {
    usize total_blocks = 0U;
    for (const foundation::io::SaveSlotRecord& slot : archive.slots) {
        if (slot.payload.size() > memcard_max_save_bytes) {
            return std::unexpected("save slot '" + slot.id + "' exceeds PS1 15-block capacity (122880 bytes)");
        }
        const usize need =
            slot.payload.empty() ? 1U : ((slot.payload.size() + memcard_block_size - 1U) / memcard_block_size);
        total_blocks += need;
    }
    if (total_blocks > memcard_slot_count) {
        return std::unexpected("archive requires " + std::to_string(total_blocks) +
                               " blocks, exceeding PS1 15-slot memory card capacity");
    }

    std::vector<std::byte> card = make_blank_memcard();
    try {
        for (const foundation::io::SaveSlotRecord& slot : archive.slots) {
            const foundation::io::SaveSection* legacy =
                slot.find_section(kMemCardLegacySectionNamespace, foundation::io::SectionKind::LegacyImport);
            const auto meta = legacy != nullptr ? decode_legacy_meta(legacy->data) : std::nullopt;
            const std::string filename = derive_card_filename(slot, meta);
            const u32 preferred =
                (meta && meta->first_slot >= 1U && meta->first_slot <= static_cast<u32>(memcard_slot_count))
                    ? meta->first_slot
                    : 0U;
            (void)write_memcard_save(card, filename, slot.payload, preferred);
        }
    } catch (const std::exception& ex) {
        return std::unexpected(std::string{"failed to export archive to memory card: "} + ex.what());
    }

    if (!validate_memcard(card)) {
        return std::unexpected("exported memory card image failed validation");
    }
    return card;
}

} // namespace content::retail
