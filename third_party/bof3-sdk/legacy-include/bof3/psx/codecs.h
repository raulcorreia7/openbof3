#pragma once

/* Umbrella header for quarantined legacy PS1 and retail BOF3 import codec ABIs. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define BOF3_LEGACY_PSX_ABI_VERSION_MAJOR 1U
#define BOF3_LEGACY_PSX_ABI_VERSION_MINOR 0U
#define BOF3_LEGACY_PSX_ABI_VERSION_PATCH 0U
#define BOF3_LEGACY_PSX_ABI_VERSION                                                  \
    BOF3_ABI_MAKE_VERSION(BOF3_LEGACY_PSX_ABI_VERSION_MAJOR,                         \
                          BOF3_LEGACY_PSX_ABI_VERSION_MINOR,                         \
                          BOF3_LEGACY_PSX_ABI_VERSION_PATCH)

BOF3_ABI_EXPORT uint32_t BOF3_ABI_CALL bof3_legacy_psx_abi_version(void);

#ifdef __cplusplus
}
#endif

#include "bof3/psx/audio.h"
#include "bof3/psx/cdrom.h"
#include "bof3/psx/emi.h"
#include "bof3/psx/memcard.h"
#include "bof3/psx/text.h"
#include "bof3/psx/tim.h"
