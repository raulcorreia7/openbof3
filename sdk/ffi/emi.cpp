#include <bof3/assets/formats/emi.hpp>

#include "ffi_internal.hpp"

#include <cstring>

using namespace core;
using openbof::detail::ffi::AsConstBytes;
using openbof::detail::ffi::Guard;

extern "C" {

openbof_status_t openbof_emi_inspect(const u8* bytes, usize len, openbof_emi_info_t* out_info) {
    if (!bytes || !out_info) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto archive = bof3::assets::formats::ParseEmi(AsConstBytes(bytes, len));
        std::memset(out_info, 0, sizeof(*out_info));
        out_info->version = archive.version;
        out_info->entry_count = static_cast<u32>(archive.entries.size());
        out_info->sector_size = static_cast<u32>(bof3::assets::formats::kEmiSectorSize);
        std::memcpy(out_info->magic, archive.magic.data(), archive.magic.size());
        out_info->magic[archive.magic.size()] = '\0';
        return OPENBOF_STATUS_OK;
    });
}

openbof_status_t openbof_emi_entry_info(const u8* bytes, usize len, u32 index, openbof_emi_entry_info_t* out_entry) {
    if (!bytes || !out_entry) {
        return OPENBOF_STATUS_INVALID_ARGUMENT;
    }
    return Guard([&] {
        const auto archive = bof3::assets::formats::ParseEmi(AsConstBytes(bytes, len));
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
    return Guard([&] {
        const auto archive = bof3::assets::formats::ParseEmi(AsConstBytes(bytes, len));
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

} // extern "C"
