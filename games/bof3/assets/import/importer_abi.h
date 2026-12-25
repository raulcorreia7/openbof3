#pragma once

/* Pure C11 ABI for the optional retail importer shared library (bof3_importer.{dll,so,dylib}).
 * Zero C++ STL or engine-internal types cross this extern "C" boundary. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOF3_IMPORTER_ABI_VERSION 1u

typedef struct Bof3ImporterByteView {
    const uint8_t* data;
    size_t size;
} Bof3ImporterByteView;

typedef struct Bof3ImporterStrView {
    const char* utf8;
    size_t size;
} Bof3ImporterStrView;

typedef struct bof3_importer_handle Bof3ImporterHandle;

/* Open a retail source (.cue/.bin/.iso/.img or extracted directory). Returns NULL on error. */
Bof3ImporterHandle* bof3_importer_open(const char* source_path, char* error_buf, size_t error_capacity);

/* Read a cooked chunk by logical path (e.g. "cooked/bof3/header.bin").
 * On success, *out_view references handle-owned bytes valid until the next read or close. */
bool bof3_importer_read_chunk(Bof3ImporterHandle* handle, const char* chunk_path, Bof3ImporterByteView* out_view,
                              char* error_buf, size_t error_capacity);

/* Cook a standalone deterministic .pk4 archive from source_path and optional mod paths. */
bool bof3_importer_cook_pk4(const char* source_path, const char* const* mod_paths, size_t mod_count,
                            const char* output_pk4_path, char* error_buf, size_t error_capacity);

/* Verify an existing .pk4 archive structure, pack manifest, and cooked header. */
bool bof3_importer_verify_pk4(const char* pk4_path, char* error_buf, size_t error_capacity);

/* Release an opened importer handle. Safe to call with NULL. */
void bof3_importer_close(Bof3ImporterHandle* handle);

#ifdef __cplusplus
}
#endif
