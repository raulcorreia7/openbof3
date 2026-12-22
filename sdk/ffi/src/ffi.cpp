#include <openbof/ffi.h>

#include <content/retail/emi.hpp>
#include <content/retail/memcard.hpp>
#include <content/retail/texture.hpp>
#include <content/retail/vab.hpp>

#include <algorithm>
#include <array>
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

uint8_t expand_5_to_8(uint16_t ch5) noexcept {
    return static_cast<uint8_t>((ch5 << 3U) | (ch5 >> 2U));
}

void write_psx_word_rgba(uint16_t word, uint8_t* dst) noexcept {
    dst[0] = expand_5_to_8(word & 0x1FU);
    dst[1] = expand_5_to_8((word >> 5U) & 0x1FU);
    dst[2] = expand_5_to_8((word >> 10U) & 0x1FU);
    dst[3] = (word == 0U) ? uint8_t{0x00} : ((word & 0x8000U) != 0U ? uint8_t{0x80} : uint8_t{0xFF});
}

uint8_t word_byte(const std::vector<uint16_t>& words, size_t byte_index) noexcept {
    const uint16_t word = words[byte_index / 2U];
    return static_cast<uint8_t>((byte_index % 2U == 0U) ? (word & 0xFFU) : (word >> 8U));
}

bool tim_is_indexed(content::retail::TimMode mode) noexcept {
    return mode == content::retail::TimMode::indexed4 || mode == content::retail::TimMode::indexed8;
}

openbof_status_t decode_tim_indexed(const content::retail::TimImage& tim, uint32_t clut_row, uint32_t bits,
                                    uint8_t* out_rgba) noexcept {
    const auto& clut = *tim.clut;
    const size_t row_base = static_cast<size_t>(clut_row) * static_cast<size_t>(clut.width);
    const uint32_t pixels_per_word = 16U / bits;
    const uint16_t mask = static_cast<uint16_t>((1U << bits) - 1U);
    size_t dst_offset = 0U;
    for (const uint16_t word : tim.image.words) {
        for (uint32_t lane = 0U; lane < pixels_per_word; ++lane) {
            const uint16_t idx = static_cast<uint16_t>((word >> (lane * bits)) & mask);
            if (idx >= clut.width) {
                return OPENBOF_STATUS_INVALID_FORMAT;
            }
            write_psx_word_rgba(clut.words[row_base + idx], out_rgba + dst_offset);
            dst_offset += 4U;
        }
    }
    return OPENBOF_STATUS_OK;
}

void decode_tim_direct15(const content::retail::WordGrid& image, uint8_t* out_rgba) noexcept {
    size_t dst_offset = 0U;
    for (const uint16_t word : image.words) {
        write_psx_word_rgba(word, out_rgba + dst_offset);
        dst_offset += 4U;
    }
}

void decode_tim_direct24(const content::retail::WordGrid& image, size_t pixel_count, uint8_t* out_rgba) noexcept {
    for (size_t i = 0U; i < pixel_count; ++i) {
        const size_t src = i * 3U;
        uint8_t* dst = out_rgba + i * 4U;
        dst[0] = word_byte(image.words, src);
        dst[1] = word_byte(image.words, src + 1U);
        dst[2] = word_byte(image.words, src + 2U);
        dst[3] = 0xFFU;
    }
}

openbof_status_t decode_tim_pixels(const content::retail::TimImage& tim, uint32_t clut_row, size_t pixel_count,
                                   uint8_t* out_rgba) noexcept {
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

bool tim_dimensions_valid(const content::retail::TimImage& tim, uint32_t& out_width, uint32_t& out_height,
                          size_t& out_pixels) noexcept {
    if (tim.mode == content::retail::TimMode::direct24 &&
        (static_cast<uint32_t>(tim.image.width) * 2U) % 3U != 0U) {
        return false;
    }
    const uint32_t width = tim_pixel_width(tim.mode, tim.image.width);
    const uint32_t height = static_cast<uint32_t>(tim.image.height);
    if (width == 0U || height == 0U) {
        return false;
    }
    if (static_cast<size_t>(width) > (std::numeric_limits<size_t>::max() / 4U) / static_cast<size_t>(height)) {
        return false;
    }
    out_width = width;
    out_height = height;
    out_pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    return true;
}

struct VabSampleRange {
    uint64_t offset;
    uint32_t size;
};

openbof_status_t resolve_vab_sample(const uint8_t* vh_bytes, size_t vh_len, size_t vb_len, uint32_t sample_index,
                                    VabSampleRange& out_range) {
    const auto header = content::retail::parse_vab_header(as_const_bytes(vh_bytes, vh_len));
    if (sample_index == 0U || sample_index > header.sample_count) {
        return OPENBOF_STATUS_OUT_OF_RANGE;
    }
    uint64_t offset = 0U;
    for (uint32_t i = 1U; i < sample_index; ++i) {
        offset += static_cast<uint64_t>(header.sample_sizes[i]) * 8U;
    }
    const uint32_t size = static_cast<uint32_t>(header.sample_sizes[sample_index]) * 8U;
    const uint64_t body_len = static_cast<uint64_t>(vb_len);
    if (offset > body_len || static_cast<uint64_t>(size) > body_len - offset) {
        return OPENBOF_STATUS_INVALID_FORMAT;
    }
    out_range = {offset, size};
    return OPENBOF_STATUS_OK;
}

constexpr size_t adpcm_block_bytes = 16U;
constexpr size_t adpcm_block_samples = 28U;
constexpr std::array<int32_t, 5> adpcm_filter_pos{0, 60, 115, 98, 122};
constexpr std::array<int32_t, 5> adpcm_filter_neg{0, 0, -52, -55, -60};

int16_t decode_adpcm_nibble(uint8_t nibble, uint32_t shift, uint32_t filter, int32_t& p1, int32_t& p2) noexcept {
    const auto raw = static_cast<int16_t>(static_cast<uint16_t>(nibble & 0x0FU) << 12U);
    const int32_t scaled = static_cast<int32_t>(raw >> shift);
    const int32_t pred = ((p1 * adpcm_filter_pos[filter]) >> 6) + ((p2 * adpcm_filter_neg[filter]) >> 6);
    const auto out = static_cast<int16_t>(std::clamp(scaled + pred, -32768, 32767));
    p2 = p1;
    p1 = out;
    return out;
}

void decode_adpcm_block(const uint8_t* block, int16_t* out_samples, int32_t& p1, int32_t& p2) noexcept {
    const uint32_t raw_shift = static_cast<uint32_t>(block[0] & 0x0FU);
    const uint32_t shift = raw_shift > 12U ? 9U : raw_shift;
    const uint32_t raw_filter = static_cast<uint32_t>((block[0] >> 4U) & 0x0FU);
    const uint32_t filter = raw_filter > 4U ? 0U : raw_filter;
    for (size_t i = 0U; i < adpcm_block_samples; ++i) {
        const uint8_t byte = block[2U + i / 2U];
        const uint8_t nibble = (i % 2U == 0U) ? (byte & 0x0FU) : static_cast<uint8_t>(byte >> 4U);
        out_samples[i] = decode_adpcm_nibble(nibble, shift, filter, p1, p2);
    }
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

openbof_status_t openbof_emi_extract_entry(const uint8_t* bytes, size_t len, uint32_t index, uint8_t* out_buf,
                                           size_t buf_cap, size_t* out_written) {
    if (!bytes || !out_written || (out_buf == nullptr && buf_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto archive = content::retail::parse_emi(as_const_bytes(bytes, len));
        if (static_cast<size_t>(index) >= archive.entries.size()) {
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

openbof_status_t openbof_tim_decode_rgba8(const uint8_t* bytes, size_t len, uint32_t clut_row, uint8_t* out_rgba,
                                          size_t rgba_cap, uint32_t* out_width, uint32_t* out_height) {
    if (!bytes || !out_width || !out_height || (out_rgba == nullptr && rgba_cap != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto tim = content::retail::decode_tim(as_const_bytes(bytes, len));
        uint32_t width = 0U;
        uint32_t height = 0U;
        size_t pixel_count = 0U;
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

openbof_status_t openbof_vab_sample_info(const uint8_t* vh_bytes, size_t vh_len, const uint8_t* vb_bytes,
                                         size_t vb_len, uint32_t sample_index, uint64_t* out_offset,
                                         uint32_t* out_bytes) {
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

openbof_status_t openbof_vab_decode_sample_pcm16(const uint8_t* vh_bytes, size_t vh_len, const uint8_t* vb_bytes,
                                                 size_t vb_len, uint32_t sample_index, int16_t* out_pcm,
                                                 size_t pcm_cap_samples, size_t* out_samples) {
    if (!vh_bytes || !out_samples || (vb_len > 0U && !vb_bytes) || (out_pcm == nullptr && pcm_cap_samples != 0U)) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        VabSampleRange range{};
        const auto status = resolve_vab_sample(vh_bytes, vh_len, vb_len, sample_index, range);
        if (status != OPENBOF_STATUS_OK) {
            return status;
        }
        const size_t blocks = static_cast<size_t>(range.size) / adpcm_block_bytes;
        const size_t required = blocks * adpcm_block_samples;
        *out_samples = required;
        if (out_pcm == nullptr) {
            return OPENBOF_STATUS_OK;
        }
        if (pcm_cap_samples < required) {
            return OPENBOF_STATUS_BUFFER_TOO_SMALL;
        }
        int32_t p1 = 0;
        int32_t p2 = 0;
        for (size_t b = 0U; b < blocks; ++b) {
            const uint8_t* block = vb_bytes + static_cast<size_t>(range.offset) + b * adpcm_block_bytes;
            decode_adpcm_block(block, out_pcm + b * adpcm_block_samples, p1, p2);
        }
        return OPENBOF_STATUS_OK;
    });
}

} // extern "C"
