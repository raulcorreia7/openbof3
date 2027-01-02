#include <bof3/psx/codecs.h>
#include <engine/core/scalars.hpp>

extern "C" {

core::u32 BOF3_ABI_CALL bof3_legacy_psx_abi_version(void) {
    return BOF3_LEGACY_PSX_ABI_VERSION;
}

} // extern "C"
