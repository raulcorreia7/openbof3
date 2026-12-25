#include "ffi_internal.hpp"

extern "C" {

core::u32 openbof_ffi_abi_version(void) {
    return OPENBOF_FFI_ABI_VERSION;
}

} // extern "C"
