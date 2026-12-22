#include <content/retail/emi.hpp>
#include <content/retail/memcard.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>
#include <foundation/base/scalars.hpp>
#include <openbof/ffi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>

using namespace foundation::scalars;

namespace {

std::span<const std::byte> as_const_bytes(const u8* data, usize len) noexcept {
    return {reinterpret_cast<const std::byte*>(data), len};
}

std::span<std::byte> as_mut_bytes(u8* data, usize len) noexcept {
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

u32 tim_pixel_width(content::retail::TimMode mode, u16 width_words) noexcept {
    switch (mode) {
    case content::retail::TimMode::indexed4:
        return static_cast<u32>(width_words) * 4U;
    case content::retail::TimMode::indexed8:
        return static_cast<u32>(width_words) * 2U;
    case content::retail::TimMode::direct15:
        return static_cast<u32>(width_words);
    case content::retail::TimMode::direct24:
        return (static_cast<u32>(width_words) * 2U) / 3U;
    }
    return 0U;
}

u8 expand_5_to_8(u16 ch5) noexcept {
    return static_cast<u8>((ch5 << 3U) | (ch5 >> 2U));
}

void write_psx_word_rgba(u16 word, u8* dst) noexcept {
    dst[0] = expand_5_to_8(word & 0x1FU);
    dst[1] = expand_5_to_8((word >> 5U) & 0x1FU);
    dst[2] = expand_5_to_8((word >> 10U) & 0x1FU);
    if (word == 0U) {
        dst[3] = u8{0x00};
    } else if ((word & 0x8000U) != 0U) {
        dst[3] = u8{0x80};
    } else {
        dst[3] = u8{0xFF};
    }
}

u8 word_byte(const std::vector<u16>& words, usize byte_index) noexcept {
    const u16 word = words[byte_index / 2U];
    return static_cast<u8>((byte_index % 2U == 0U) ? (word & 0xFFU) : (word >> 8U));
}

bool tim_is_indexed(content::retail::TimMode mode) noexcept {
    return mode == content::retail::TimMode::indexed4 || mode == content::retail::TimMode::indexed8;
}

openbof_status_t decode_tim_indexed(const content::retail::TimImage& tim, u32 clut_row, u32 bits,
                                    u8* out_rgba) noexcept {
    const auto& clut = *tim.clut;
    const usize row_base = static_cast<usize>(clut_row) * static_cast<usize>(clut.width);
    const u32 pixels_per_word = 16U / bits;
    const u16 mask = static_cast<u16>((1U << bits) - 1U);
    usize dst_offset = 0U;
    for (const u16 word : tim.image.words) {
        for (u32 lane = 0U; lane < pixels_per_word; ++lane) {
            const u16 idx = static_cast<u16>((word >> (lane * bits)) & mask);
            if (idx >= clut.width) {
                return OPENBOF_STATUS_INVALID_FORMAT;
            }
            write_psx_word_rgba(clut.words[row_base + idx], out_rgba + dst_offset);
            dst_offset += 4U;
        }
    }
    return OPENBOF_STATUS_OK;
}

void decode_tim_direct15(const content::retail::WordGrid& image, u8* out_rgba) noexcept {
    usize dst_offset = 0U;
    for (const u16 word : image.words) {
        write_psx_word_rgba(word, out_rgba + dst_offset);
        dst_offset += 4U;
    }
}

void decode_tim_direct24(const content::retail::WordGrid& image, usize pixel_count, u8* out_rgba) noexcept {
    for (usize i = 0U; i < pixel_count; ++i) {
        const usize src = i * 3U;
        u8* dst = out_rgba + i * 4U;
        dst[0] = word_byte(image.words, src);
        dst[1] = word_byte(image.words, src + 1U);
        dst[2] = word_byte(image.words, src + 2U);
        dst[3] = 0xFFU;
    }
}

openbof_status_t decode_tim_pixels(const content::retail::TimImage& tim, u32 clut_row, usize pixel_count,
                                   u8* out_rgba) noexcept {
    switch (tim.mode) {
    case content::retail::TimMode::indexed4:
        return decode_tim_indexed(tim, clut_row, 4U, out_rgba);
    case content::retail::TimMode::indexed8:
        return decode_tim_indexed(tim, clut_row, 8U, out_rgba);
    case content::retail::TimMode::direct15:
        decode_tim_direct15(tim.image, out_rgba);
        return OPENBOF_STATUS_OK;
    case content::retail::TimMode::direct24:
        decode_tim_direct24(tim.image, pixel_count, out_rgba);
        return OPENBOF_STATUS_OK;
    }
    return OPENBOF_STATUS_INVALID_FORMAT;
}

bool tim_dimensions_valid(const content::retail::TimImage& tim, u32& out_width, u32& out_height,
                          usize& out_pixels) noexcept {
    if (tim.mode == content::retail::TimMode::direct24 && (static_cast<u32>(tim.image.width) * 2U) % 3U != 0U) {
        return false;
    }
    const u32 width = tim_pixel_width(tim.mode, tim.image.width);
    const u32 height = static_cast<u32>(tim.image.height);
    if (width == 0U || height == 0U) {
        return false;
    }
    if (static_cast<usize>(width) > (std::numeric_limits<usize>::max() / 4U) / static_cast<usize>(height)) {
        return false;
    }
    out_width = width;
    out_height = height;
    out_pixels = static_cast<usize>(width) * static_cast<usize>(height);
    return true;
}

struct VabSampleRange {
    u64 offset;
    u32 size;
};

openbof_status_t resolve_vab_sample(const u8* vh_bytes, usize vh_len, usize vb_len, u32 sample_index,
                                    VabSampleRange& out_range) {
    const auto header = content::retail::parse_vab_header(as_const_bytes(vh_bytes, vh_len));
    if (sample_index == 0U || sample_index > header.sample_count) {
        return OPENBOF_STATUS_OUT_OF_RANGE;
    }
    u64 offset = 0U;
    for (u32 i = 1U; i < sample_index; ++i) {
        offset += static_cast<u64>(header.sample_sizes[i]) * 8U;
    }
    const u32 size = static_cast<u32>(header.sample_sizes[sample_index]) * 8U;
    const u64 body_len = static_cast<u64>(vb_len);
    if (offset > body_len || static_cast<u64>(size) > body_len - offset) {
        return OPENBOF_STATUS_INVALID_FORMAT;
    }
    out_range = {offset, size};
    return OPENBOF_STATUS_OK;
}

constexpr usize adpcm_block_bytes = 16U;
constexpr usize adpcm_block_samples = 28U;
constexpr std::array<i32, 5> adpcm_filter_pos{0, 60, 115, 98, 122};
constexpr std::array<i32, 5> adpcm_filter_neg{0, 0, -52, -55, -60};

i16 decode_adpcm_nibble(u8 nibble, u32 shift, u32 filter, i32& p1, i32& p2) noexcept {
    const auto raw = static_cast<i16>(static_cast<u16>(nibble & 0x0FU) << 12U);
    const i32 scaled = static_cast<i32>(raw >> shift);
    const i32 pred = ((p1 * adpcm_filter_pos[filter]) >> 6) + ((p2 * adpcm_filter_neg[filter]) >> 6);
    const auto out = static_cast<i16>(std::clamp(scaled + pred, -32768, 32767));
    p2 = p1;
    p1 = out;
    return out;
}

void decode_adpcm_block(const u8* block, i16* out_samples, i32& p1, i32& p2) noexcept {
    const u32 raw_shift = static_cast<u32>(block[0] & 0x0FU);
    const u32 shift = raw_shift > 12U ? 9U : raw_shift;
    const u32 raw_filter = static_cast<u32>((block[0] >> 4U) & 0x0FU);
    const u32 filter = raw_filter > 4U ? 0U : raw_filter;
    for (usize i = 0U; i < adpcm_block_samples; ++i) {
        const u8 byte = block[2U + i / 2U];
        const u8 nibble = (i % 2U == 0U) ? (byte & 0x0FU) : static_cast<u8>(byte >> 4U);
        out_samples[i] = decode_adpcm_nibble(nibble, shift, filter, p1, p2);
    }
}

} // namespace

extern "C" {

u32 openbof_ffi_abi_version(void) {
    return OPENBOF_FFI_ABI_VERSION;
}

openbof_status_t openbof_memcard_frame_checksum(const u8* frame, usize frame_len, u8* out_checksum) {
    if (!frame || !out_checksum || frame_len != content::retail::memcard_frame_size) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto bytes = std::span<const std::byte, content::retail::memcard_frame_size>(
            reinterpret_cast<const std::byte*>(frame), content::retail::memcard_frame_size);
        *out_checksum = content::retail::memcard_frame_checksum(bytes);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_validate(const u8* card, usize card_len, u8* out_valid) {
    if (!out_valid || (card_len > 0U && !card)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        *out_valid = (card != nullptr && content::retail::validate_memcard(as_const_bytes(card, card_len))) ? 1U : 0U;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_memcard_format_blank(u8* out_card, usize card_len) {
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

openbof_status_t openbof_memcard_read_slot(const u8* card, usize card_len, u32 slot,
                                           openbof_memcard_slot_info_t* out_info, u8* out_data, usize data_len) {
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
        const usize copy_len = std::min(slot_data.info.filename.size(), OPENBOF_MEMCARD_NAME_CAPACITY - 1U);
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

openbof_status_t openbof_memcard_write_slot(u8* card, usize card_len, u32 slot, const char* filename, const u8* data,
                                            usize data_len) {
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

openbof_status_t openbof_emi_inspect(const u8* bytes, usize len, openbof_emi_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->version = archive.version;
        out_info->entry_count = static_cast<u32>(archive.entries.size());
        out_info->sector_size = static_cast<u32>(content::retail::emi_sector_size);
        std::memcpy(out_info->magic, archive.magic.data(), archive.magic.size());
        out_info->magic[archive.magic.size()] = '\0';
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_emi_entry_info(const u8* bytes, usize len, u32 index, openbof_emi_entry_info_t* out_entry) {
    if (!bytes || !out_entry) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        if (static_cast<usize>(index) >= archive.entries.size()) {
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

openbof_status_t openbof_emi_extract_entry(const u8* bytes, usize len, u32 index, u8* out_buf, usize buf_cap,
                                           usize* out_written) {
    if (!bytes || !out_written || (out_buf == nullptr && buf_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        if (static_cast<usize>(index) >= archive.entries.size()) {
            return OPENBOF_STATUS_OUT_OF_RANGE;
        }
        const auto& payload = archive.entries[index].payload;
        *out_written = payload.size();
        if (out_buf == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (buf_cap < payload.size()) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        if (!payload.empty()) {
            std::memcpy(out_buf, payload.data(), payload.size());
        }
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_tim_inspect(const u8* bytes, usize len, openbof_tim_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = content::retail::decode_tim(as_const_bytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->mode = static_cast<u32>(tim.mode);
        out_info->flags = tim.reserved_flags | (tim.clut ? 8U : 0U) | static_cast<u32>(tim.mode);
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
        out_info->pixel_height = static_cast<u32>(tim.image.height);
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_tim_decode_rgba8(const u8* bytes, usize len, u32 clut_row, u8* out_rgba, usize rgba_cap,
                                          u32* out_width, u32* out_height) {
    if (!bytes || !out_width || !out_height || (out_rgba == nullptr && rgba_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = content::retail::decode_tim(as_const_bytes(bytes, len));
        u32 width = 0U;
        u32 height = 0U;
        usize pixel_count = 0U;
        if (!tim_dimensions_valid(tim, width, height, pixel_count)) {
            return OPENBOF_STATUS_INVALID_FORMAT;
        }
        if (tim_is_indexed(tim.mode) && (!tim.clut || clut_row >= tim.clut->height)) {
            return OPENBOF_STATUS_OUT_OF_RANGE;
        }
        *out_width = width;
        *out_height = height;
        if (out_rgba == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (rgba_cap < pixel_count * 4U) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        return decode_tim_pixels(tim, clut_row, pixel_count, out_rgba);
    });
}

openbof_status_t openbof_vab_inspect(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                     openbof_vab_info_t* out_info) {
    if (!vh_bytes || !out_info || (vb_len > 0U && !vb_bytes)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    if (vh_len > std::numeric_limits<u32>::max() || vb_len > std::numeric_limits<u32>::max()) {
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
        out_info->header_bytes = static_cast<u32>(vh_len);
        out_info->body_bytes = static_cast<u32>(vb_len);
        out_info->program_blocks = static_cast<u32>(header.blocks.size());
        out_info->tone_count = header.tone_count;
        out_info->sample_count = header.sample_count;
        out_info->adpcm_frames = static_cast<u32>(body.frames.size());
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_vab_sample_info(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                         u32 sample_index, u64* out_offset, u32* out_bytes) {
    if (!vh_bytes || !out_offset || !out_bytes || (vb_len > 0U && !vb_bytes)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        VabSampleRange range{};
        const auto status = resolve_vab_sample(vh_bytes, vh_len, vb_len, sample_index, range);
        if (status != OPENBOF_STATUS_OK) {
            return status;
        }
        *out_offset = range.offset;
        *out_bytes = range.size;
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_vab_decode_sample_pcm16(const u8* vh_bytes, usize vh_len, const u8* vb_bytes, usize vb_len,
                                                 u32 sample_index, i16* out_pcm, usize pcm_cap_samples,
                                                 usize* out_samples) {
    if (!vh_bytes || !out_samples || (vb_len > 0U && !vb_bytes) || (out_pcm == nullptr && pcm_cap_samples != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        VabSampleRange range{};
        const auto status = resolve_vab_sample(vh_bytes, vh_len, vb_len, sample_index, range);
        if (status != OPENBOF_STATUS_OK) {
            return status;
        }
        const usize blocks = static_cast<usize>(range.size) / adpcm_block_bytes;
        const usize required = blocks * adpcm_block_samples;
        *out_samples = required;
        if (out_pcm == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (pcm_cap_samples < required) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        i32 p1 = 0;
        i32 p2 = 0;
        for (usize b = 0U; b < blocks; ++b) {
            const u8* block = vb_bytes + static_cast<usize>(range.offset) + b * adpcm_block_bytes;
            decode_adpcm_block(block, out_pcm + b * adpcm_block_samples, p1, p2);
        }
        return OPENBOF_STATUS_OK;
    });
}

} // extern "C"
