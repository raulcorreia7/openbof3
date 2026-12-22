#include <openbof/ffi.h>

#include <content/retail/emi.hpp>
#include <content/retail/memcard.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>

namespace {

std::span<const std::byte> as_const_bytes(const uint8_t* data, size_t len) noexcept {
    return {reinterpret_cast<const std::byte*>(data), len};
}

std::span<std::byte> as_mut_bytes(uint8_t* data, size_t len) noexcept {
    return {reinterpret_cast<std::byte*>(data), len};
}

template <typename Fn> openbof_status_t guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (const std::invalid_argument&) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    } catch (const std::out_of_range&) {
        return OPENBOF_STATUS_OUT_OF_RANGE;
    } catch (const std::runtime_error&) {
        return OPENBOF_STATUS_INVALID_FORMAT;
    } catch (...) {
        return OPENBOF_STATUS_INTERNAL_ERROR;
    }
}

uint32_t tim_pixel_width(content::retail::TimMode mode, uint16_t width_words) noexcept {
    switch (mode) {
    case content::retail::TimMode::indexed4:
        return static_cast<uint32_t>(width_words) * 4U;
    case content::retail::TimMode::indexed8:
        return static_cast<uint32_t>(width_words) * 2U;
    case content::retail::TimMode::direct15:
        return static_cast<uint32_t>(width_words);
    case content::retail::TimMode::direct24:
        return (static_cast<uint32_t>(width_words) * 2U) / 3U;
    }
    return 0U;
}

} // namespace

extern "C" {

uint32_t openbof_ffi_abi_version(void) {
    return OPENBOF_FFI_ABI_VERSION;
}

openbof_status_t openbof_memcard_frame_checksum(const uint8_t* frame, size_t frame_len, uint8_t* out_checksum) {
    if (!frame || !out_checksum || frame_len != content::retail::memcard_frame_size) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto bytes =
            std::span<const std::byte, content::retail::memcard_frame_size>(reinterpret_cast<const std::byte*>(frame),
                                                                           content::retail::memcard_frame_size);
        *out_checksum = content::retail::memcard_frame_checksum(bytes);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_validate(const uint8_t* card, size_t card_len, uint8_t* out_valid) {
    if (!out_valid || (card_len > 0U && !card)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        *out_valid = (card != nullptr && content::retail::validate_memcard(as_const_bytes(card, card_len))) ? 1U : 0U;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_format_blank(uint8_t* out_card, size_t card_len) {
    if (!out_card || card_len != content::retail::memcard_size) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto bytes = std::span<std::byte, content::retail::memcard_size>(reinterpret_cast<std::byte*>(out_card),
                                                                               content::retail::memcard_size);
        content::retail::format_blank_memcard(bytes);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_read_slot(const uint8_t* card, size_t card_len, uint32_t slot,
                                           openbof_memcard_slot_info_t* out_info, uint8_t* out_data, size_t data_len) {
    if (!card || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (out_data != nullptr && data_len < content::retail::memcard_block_size) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (out_data == nullptr && data_len != 0U) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto slot_data = content::retail::read_memcard_slot(as_const_bytes(card, card_len), slot);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->state = slot_data.info.state;
        out_info->size = slot_data.info.size;
        out_info->next_block = slot_data.info.next_block;
        out_info->occupied = slot_data.info.occupied ? 1U : 0U;
        const size_t copy_len = std::min(slot_data.info.filename.size(), OPENBOF_MEMCARD_NAME_CAPACITY - 1U);
        if (copy_len > 0U) {
            std::memcpy(out_info->filename, slot_data.info.filename.data(), copy_len);
        }
        out_info->filename[copy_len] = '\0';
        if (out_data != nullptr) {
            std::memcpy(out_data, slot_data.data.data(), content::retail::memcard_block_size);
        }
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_write_slot(uint8_t* card, size_t card_len, uint32_t slot, const char* filename,
                                            const uint8_t* data, size_t data_len) {
    if (!card || !filename) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (data == nullptr && data_len != 0U) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (data != nullptr && data_len != content::retail::memcard_block_size) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto payload = data != nullptr ? as_const_bytes(data, data_len) : std::span<const std::byte>{};
        content::retail::write_memcard_slot(as_mut_bytes(card, card_len), slot, std::string_view(filename), payload);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_emi_inspect(const uint8_t* bytes, size_t len, openbof_emi_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->version = archive.version;
        out_info->entry_count = static_cast<uint32_t>(archive.entries.size());
        out_info->sector_size = static_cast<uint32_t>(content::retail::emi_sector_size);
        std::memcpy(out_info->magic, archive.magic.data(), archive.magic.size());
        out_info->magic[archive.magic.size()] = '\0';
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_emi_entry_info(const uint8_t* bytes, size_t len, uint32_t index,
                                        openbof_emi_entry_info_t* out_entry) {
    if (!bytes || !out_entry) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        if (static_cast<size_t>(index) >= archive.entries.size()) {
            return OPENBOF_STATUS_OUT_OF_RANGE;
        }
        const auto& entry = archive.entries[index];
        out_entry->offset = entry.offset;
        out_entry->size = entry.size;
        out_entry->ram_ptr = entry.ram_ptr;
        out_entry->first_word = entry.first_word;
        out_entry->file_type = entry.file_type;
        out_entry->table_unknown = entry.table_unknown;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_tim_inspect(const uint8_t* bytes, size_t len, openbof_tim_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = content::retail::decode_tim(as_const_bytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->mode = static_cast<uint32_t>(tim.mode);
        out_info->flags = tim.reserved_flags | (tim.clut ? 8U : 0U) | static_cast<uint32_t>(tim.mode);
        if (tim.clut) {
            out_info->has_clut = 1U;
            out_info->clut_x = tim.clut->x;
            out_info->clut_y = tim.clut->y;
            out_info->clut_width_words = tim.clut->width;
            out_info->clut_height = tim.clut->height;
        }
        out_info->image_x = tim.image.x;
        out_info->image_y = tim.image.y;
        out_info->image_width_words = tim.image.width;
        out_info->image_height = tim.image.height;
        out_info->pixel_width = tim_pixel_width(tim.mode, tim.image.width);
        out_info->pixel_height = static_cast<uint32_t>(tim.image.height);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_vab_inspect(const uint8_t* vh_bytes, size_t vh_len, const uint8_t* vb_bytes, size_t vb_len,
                                     openbof_vab_info_t* out_info) {
    if (!vh_bytes || !out_info || (vb_len > 0U && !vb_bytes)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (vh_len > std::numeric_limits<uint32_t>::max() || vb_len > std::numeric_limits<uint32_t>::max()) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto header = content::retail::parse_vab_header(as_const_bytes(vh_bytes, vh_len));
        const auto body_span = vb_bytes != nullptr ? as_const_bytes(vb_bytes, vb_len) : std::span<const std::byte>{};
        const auto body = content::retail::parse_vab_body(body_span);
        content::retail::validate_bank(header, body);
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->version = 7U;
        out_info->id = header.id;
        out_info->bank_bytes = header.bank_bytes;
        out_info->header_bytes = static_cast<uint32_t>(vh_len);
        out_info->body_bytes = static_cast<uint32_t>(vb_len);
        out_info->program_blocks = static_cast<uint32_t>(header.blocks.size());
        out_info->tone_count = header.tone_count;
        out_info->sample_count = header.sample_count;
        out_info->adpcm_frames = static_cast<uint32_t>(body.frames.size());
        return OPENBOF_STATUS_OK;
    });
}

} // extern "C"
