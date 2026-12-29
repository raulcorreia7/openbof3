#include <bof3/assets/formats/memcard.hpp>

#include "internal.hpp"

#include <algorithm>
#include <cstring>
#include <string_view>

using namespace core;
using openbof::detail::ffi::AsConstBytes;
using openbof::detail::ffi::AsMutBytes;
using openbof::detail::ffi::Guard;

extern "C" {

core::u32 openbof_ffi_abi_version(void) {
    return OPENBOF_FFI_ABI_VERSION;
}

openbof_status_t openbof_memcard_frame_checksum(const u8* frame, usize frame_len, u8* out_checksum) {
    if (!frame || !out_checksum || frame_len != bof3::assets::formats::kMemcardFrameSize) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto bytes = std::span<const std::byte, bof3::assets::formats::kMemcardFrameSize>(
            reinterpret_cast<const std::byte*>(frame), bof3::assets::formats::kMemcardFrameSize);
        *out_checksum = bof3::assets::formats::MemcardFrameChecksum(bytes);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_validate(const u8* card, usize card_len, u8* out_valid) {
    if (!out_valid || (card_len > 0U && !card)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        *out_valid =
            (card != nullptr && bof3::assets::formats::ValidateMemcard(AsConstBytes(card, card_len))) ? 1U : 0U;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_format_blank(u8* out_card, usize card_len) {
    if (!out_card || card_len != bof3::assets::formats::kMemcardSize) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto bytes = std::span<std::byte, bof3::assets::formats::kMemcardSize>(
            reinterpret_cast<std::byte*>(out_card), bof3::assets::formats::kMemcardSize);
        bof3::assets::formats::FormatBlankMemcard(bytes);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_read_slot(const u8* card, usize card_len, u32 slot,
                                           openbof_memcard_slot_info_t* out_info, u8* out_data, usize data_len) {
    if (!card || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (out_data != nullptr && data_len < bof3::assets::formats::kMemcardBlockSize) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (out_data == nullptr && data_len != 0U) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto slot_data = bof3::assets::formats::ReadMemcardSlot(AsConstBytes(card, card_len), slot);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->state = slot_data.info.state;
        out_info->size = slot_data.info.size;
        out_info->next_block = slot_data.info.next_block;
        out_info->occupied = slot_data.info.occupied ? 1U : 0U;
        const usize copy_len = std::min(slot_data.info.filename.size(), OPENBOF_MEMCARD_NAME_CAPACITY - 1U);
        if (copy_len > 0U) {
            std::memcpy(out_info->filename, slot_data.info.filename.data(), copy_len);
        }
        out_info->filename[copy_len] = '\0';
        if (out_data != nullptr) {
            std::memcpy(out_data, slot_data.data.data(), bof3::assets::formats::kMemcardBlockSize);
        }
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_write_slot(u8* card, usize card_len, u32 slot, const char* filename, const u8* data,
                                            usize data_len) {
    if (!card || !filename) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (data == nullptr && data_len != 0U) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (data != nullptr && data_len != bof3::assets::formats::kMemcardBlockSize) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto payload = data != nullptr ? AsConstBytes(data, data_len) : std::span<const std::byte>{};
        bof3::assets::formats::WriteMemcardSlot(AsMutBytes(card, card_len), slot, std::string_view(filename), payload);
        return OPENBOF_STATUS_OK;
    });
}

} // extern "C"
