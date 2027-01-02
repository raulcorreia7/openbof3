#include <bof3/abi/types.h>
#include <engine/core/scalars.hpp>

#include <utility>

extern "C" {

core::u32 BOF3_ABI_CALL bof3_sdk_abi_version(void) {
    return BOF3_SDK_ABI_VERSION;
}

const char* BOF3_ABI_CALL bof3_sdk_status_name(bof3_status_t status) {
    static constexpr std::pair<bof3_status_t, const char*> kNames[] = {
        {BOF3_STATUS_OK, "ok"},
        {BOF3_STATUS_INVALID_ARGUMENT, "invalid argument"},
        {BOF3_STATUS_INVALID_STATE, "invalid state"},
        {BOF3_STATUS_OUT_OF_MEMORY, "out of memory"},
        {BOF3_STATUS_BUFFER_TOO_SMALL, "buffer too small"},
        {BOF3_STATUS_NOT_FOUND, "not found"},
        {BOF3_STATUS_IO_ERROR, "io error"},
        {BOF3_STATUS_UNSUPPORTED, "unsupported"},
        {BOF3_STATUS_CORRUPT_DATA, "corrupt data"},
        {BOF3_STATUS_INTERNAL_ERROR, "internal error"},
        {BOF3_STATUS_CANCELLED, "cancelled"},
        {BOF3_STATUS_CONFLICT, "conflict"},
        {BOF3_STATUS_CYCLE, "cycle"},
        {BOF3_STATUS_VERSION_MISMATCH, "version mismatch"},
        {BOF3_STATUS_DISABLED, "disabled"},
    };
    for (const auto& [code, name] : kNames) {
        if (code == status) return name;
    }
    return "unknown";
}

} // extern "C"
