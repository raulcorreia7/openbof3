#include <bof3/assets/formats/memcard.hpp>
#include <bof3/psx/memcard.h>

#include "psx_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <utility>

namespace {

constexpr core::usize kVgsHeaderBytes = 64u;
constexpr core::usize kGmeHeaderBytes = 3904u;
constexpr std::array<char, 4u> kVgsMagic{'V', 'g', 's', 'M'};
constexpr core::StrView kGmeMagic{"123-456-STD"};

void CopyName(core::StrView src, char dst[BOF3_MEMCARD_NAME_CAPACITY]) noexcept {
    std::memset(dst, 0, BOF3_MEMCARD_NAME_CAPACITY);
    const core::usize n = std::min(src.size(), static_cast<core::usize>(BOF3_MEMCARD_NAME_CAPACITY - 1u));
    if (n > 0u) std::memcpy(dst, src.data(), n);
}

[[nodiscard]] bof3_memcard_slot_state_t MapState(core::u32 state) noexcept {
    static constexpr std::pair<core::u32, bof3_memcard_slot_state_t> kStates[] = {
        {bof3::assets::formats::kMemcardStateFree, BOF3_MEMCARD_SLOT_FREE},
        {bof3::assets::formats::kMemcardStateInUseFirst, BOF3_MEMCARD_SLOT_IN_USE_FIRST},
        {bof3::assets::formats::kMemcardStateInUseMid, BOF3_MEMCARD_SLOT_IN_USE_MID},
        {bof3::assets::formats::kMemcardStateInUseLast, BOF3_MEMCARD_SLOT_IN_USE_LAST},
        {bof3::assets::formats::kMemcardStateDeletedFirst, BOF3_MEMCARD_SLOT_DELETED_FIRST},
        {bof3::assets::formats::kMemcardStateDeletedMid, BOF3_MEMCARD_SLOT_DELETED_MID},
        {bof3::assets::formats::kMemcardStateDeletedLast, BOF3_MEMCARD_SLOT_DELETED_LAST},
    };
    for (const auto& [raw, mapped] : kStates) {
        if (raw == state) return mapped;
    }
    return BOF3_MEMCARD_SLOT_CORRUPT;
}

[[nodiscard]] core::u32 FindSaveHeadSlot(core::ByteSpan image, core::StrView name) {
    const auto saves = bof3::assets::formats::ListMemcardSaves(image);
    for (const auto& save : saves) {
        if (save.filename == name) return save.first_slot;
    }
    return 0u;
}

} // namespace

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_memcard_detect_format(bof3_bytes_view_t image, bof3_memcard_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(image) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
    if (image.size == BOF3_MEMCARD_IMAGE_BYTES) {
        out_info->format = BOF3_MEMCARD_FORMAT_RAW_MCR;
        out_info->header_offset_bytes = 0u;
        return BOF3_STATUS_OK;
    }
    if (image.size == BOF3_MEMCARD_IMAGE_BYTES + kVgsHeaderBytes &&
        std::memcmp(image.data, kVgsMagic.data(), kVgsMagic.size()) == 0) {
        out_info->format = BOF3_MEMCARD_FORMAT_VGS_MEM;
        out_info->header_offset_bytes = static_cast<core::u32>(kVgsHeaderBytes);
        return BOF3_STATUS_OK;
    }
    if (image.size == BOF3_MEMCARD_IMAGE_BYTES + kGmeHeaderBytes &&
        std::memcmp(image.data, kGmeMagic.data(), kGmeMagic.size()) == 0) {
        out_info->format = BOF3_MEMCARD_FORMAT_DEX_GME;
        out_info->header_offset_bytes = static_cast<core::u32>(kGmeHeaderBytes);
        return BOF3_STATUS_OK;
    }
    out_info->format = BOF3_MEMCARD_FORMAT_UNKNOWN;
    return BOF3_STATUS_OK;
}

core::u8 BOF3_ABI_CALL bof3_memcard_frame_checksum(const core::u8 frame[BOF3_MEMCARD_FRAME_BYTES]) {
    if (frame == nullptr) return 0u;
    const std::span<const core::byte, bof3::assets::formats::kMemcardFrameSize> span{
        reinterpret_cast<const core::byte*>(frame), bof3::assets::formats::kMemcardFrameSize};
    return bof3::assets::formats::MemcardFrameChecksum(span);
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_validate(bof3_bytes_view_t image, bof3_memcard_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(image) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan bytes = psx_codecs::ToByteSpan(image);
        if (!bof3::assets::formats::ValidateMemcard(bytes)) return BOF3_STATUS_CORRUPT_DATA;
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->format = BOF3_MEMCARD_FORMAT_RAW_MCR;
        core::u32 free_slots = 0u;
        for (core::u32 slot = 1u; slot <= BOF3_MEMCARD_SLOT_COUNT; ++slot) {
            const auto info = bof3::assets::formats::ReadMemcardSlotInfo(bytes, slot);
            if (!info.occupied) ++free_slots;
        }
        out_info->free_slots = free_slots;
        out_info->save_count = static_cast<core::u32>(bof3::assets::formats::ListMemcardSaves(bytes).size());
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_format_blank(bof3_mut_bytes_view_t out_image) {
    if (out_image.data == nullptr || out_image.size != BOF3_MEMCARD_IMAGE_BYTES) return BOF3_STATUS_INVALID_ARGUMENT;
    const std::span<core::byte, bof3::assets::formats::kMemcardSize> dst{reinterpret_cast<core::byte*>(out_image.data),
                                                                         bof3::assets::formats::kMemcardSize};
    bof3::assets::formats::FormatBlankMemcard(dst);
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_read_slot_info(bof3_bytes_view_t image, core::u32 slot_index,
                                                        bof3_memcard_slot_info_t* out_info) {
    if (out_info == nullptr || !psx_codecs::ValidView(image) ||
        !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info)) || slot_index >= BOF3_MEMCARD_SLOT_COUNT) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto info = bof3::assets::formats::ReadMemcardSlotInfo(psx_codecs::ToByteSpan(image), slot_index + 1u);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
        out_info->slot_index = slot_index;
        out_info->state = MapState(info.state);
        out_info->byte_size = info.size;
        out_info->next_slot = info.next_block == bof3::assets::formats::kMemcardNextBlockEnd
                                  ? BOF3_MEMCARD_SLOT_COUNT
                                  : static_cast<core::u32>(info.next_block);
        CopyName(info.filename, out_info->name);
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_read_slot(bof3_bytes_view_t image, core::u32 slot_index,
                                                   core::u8 out_slot[BOF3_MEMCARD_SLOT_BYTES]) {
    if (out_slot == nullptr || !psx_codecs::ValidView(image) || slot_index >= BOF3_MEMCARD_SLOT_COUNT) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto slot = bof3::assets::formats::ReadMemcardSlot(psx_codecs::ToByteSpan(image), slot_index + 1u);
        std::memcpy(out_slot, slot.data.data(), BOF3_MEMCARD_SLOT_BYTES);
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_write_slot(bof3_mut_bytes_view_t image, core::u32 slot_index,
                                                    bof3_str_view_t name,
                                                    const core::u8 slot_data[BOF3_MEMCARD_SLOT_BYTES]) {
    if (image.data == nullptr || image.size != BOF3_MEMCARD_IMAGE_BYTES || !psx_codecs::ValidStrView(name) ||
        slot_index >= BOF3_MEMCARD_SLOT_COUNT) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::MutByteSpan card{reinterpret_cast<core::byte*>(image.data), image.size};
        const core::ByteSpan payload =
            slot_data != nullptr
                ? core::ByteSpan{reinterpret_cast<const core::byte*>(slot_data), BOF3_MEMCARD_SLOT_BYTES}
                : core::ByteSpan{};
        bof3::assets::formats::WriteMemcardSlot(card, slot_index + 1u, psx_codecs::ToStrView(name), payload);
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_list_saves(bof3_bytes_view_t image, bof3_memcard_save_entry_t* out_entries,
                                                    core::usize entry_capacity, core::usize* out_count) {
    if (out_count == nullptr || !psx_codecs::ValidView(image) || (entry_capacity > 0u && out_entries == nullptr)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const auto saves = bof3::assets::formats::ListMemcardSaves(psx_codecs::ToByteSpan(image));
        *out_count = saves.size();
        if (out_entries == nullptr || entry_capacity < saves.size()) return BOF3_STATUS_BUFFER_TOO_SMALL;
        for (core::usize i = 0u; i < saves.size(); ++i) {
            std::memset(&out_entries[i], 0, sizeof(out_entries[i]));
            out_entries[i].header = psx_codecs::MakeHeader(sizeof(out_entries[i]));
            out_entries[i].first_slot = saves[i].first_slot - 1u;
            out_entries[i].block_count = static_cast<core::u32>(saves[i].blocks.size());
            out_entries[i].byte_size = saves[i].declared_size;
            CopyName(saves[i].filename, out_entries[i].name);
        }
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_read_save(bof3_bytes_view_t image, bof3_str_view_t name,
                                                   bof3_mut_bytes_view_t out_data, core::usize* out_required) {
    if (out_required == nullptr || !psx_codecs::ValidView(image) || !psx_codecs::ValidStrView(name) ||
        !psx_codecs::ValidMutView(out_data)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::ByteSpan bytes = psx_codecs::ToByteSpan(image);
        const core::u32 head = FindSaveHeadSlot(bytes, psx_codecs::ToStrView(name));
        if (head == 0u) return BOF3_STATUS_NOT_FOUND;
        const auto save = bof3::assets::formats::ReadMemcardSave(bytes, head);
        const core::usize logical_size =
            save.declared_size > 0u ? std::min<core::usize>(save.declared_size, save.data.size()) : save.data.size();
        return psx_codecs::CopySized(core::ByteSpan{save.data}.first(logical_size), out_data, out_required);
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_write_save(bof3_mut_bytes_view_t image, bof3_str_view_t name,
                                                    bof3_bytes_view_t data) {
    if (image.data == nullptr || image.size != BOF3_MEMCARD_IMAGE_BYTES || !psx_codecs::ValidStrView(name) ||
        !psx_codecs::ValidView(data)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::MutByteSpan card{reinterpret_cast<core::byte*>(image.data), image.size};
        (void)bof3::assets::formats::WriteMemcardSave(card, psx_codecs::ToStrView(name), psx_codecs::ToByteSpan(data));
        return BOF3_STATUS_OK;
    });
}

bof3_status_t BOF3_ABI_CALL bof3_memcard_delete_save(bof3_mut_bytes_view_t image, bof3_str_view_t name) {
    if (image.data == nullptr || image.size != BOF3_MEMCARD_IMAGE_BYTES || !psx_codecs::ValidStrView(name)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        const core::MutByteSpan card{reinterpret_cast<core::byte*>(image.data), image.size};
        const core::u32 head = FindSaveHeadSlot(card, psx_codecs::ToStrView(name));
        if (head == 0u) return BOF3_STATUS_NOT_FOUND;
        bof3::assets::formats::DeleteMemcardSave(card, head);
        return BOF3_STATUS_OK;
    });
}

} // extern "C"
