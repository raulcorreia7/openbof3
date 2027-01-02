#pragma once

/* Umbrella header for the modern game-agnostic pure-C11 SDK ABI and the
 * versioned runtime asset override service contract. */

#include "bof3/abi/material.h"
#include "bof3/abi/mesh.h"
#include "bof3/abi/mod_archive.h"
#include "bof3/abi/texture.h"
#include "bof3/abi/types.h"
#include "bof3/abi/vfx.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct bof3_asset_store bof3_asset_store_t;
typedef struct bof3_asset_pin bof3_asset_pin_t;

typedef uint32_t bof3_override_caps_t;

#define BOF3_OVERRIDE_CAP_NONE ((bof3_override_caps_t)0U)
#define BOF3_OVERRIDE_CAP_RELOAD (1U << 0)
#define BOF3_OVERRIDE_CAP_PROVENANCE (1U << 1)
#define BOF3_OVERRIDE_CAP_ABC_STACK (1U << 2)
#define BOF3_OVERRIDE_CAP_MATERIAL (1U << 3)
#define BOF3_OVERRIDE_CAP_MESH (1U << 4)
#define BOF3_OVERRIDE_CAP_VFX (1U << 5)
#define BOF3_OVERRIDE_CAP_VANILLA_BYPASS (1U << 6)

typedef void(BOF3_ABI_CALL* bof3_asset_change_fn)(void* userdata,
                                                  const bof3_semantic_hit_t* changed);

/* Versioned runtime override service vtable.
 * All borrowed views populated by pin-scoped lookups remain valid until
 * unpin(pin) is called. Change callbacks run on the host thread at a frame
 * boundary. */
typedef struct bof3_asset_override_api
{
    bof3_abi_header_t header;
    bof3_override_caps_t capabilities;
    uint32_t reserved;
    bof3_asset_store_t*(BOF3_ABI_CALL* get_store)(void* host);
    bof3_status_t(BOF3_ABI_CALL* pin)(bof3_asset_store_t* store, bof3_asset_pin_t** out_pin);
    void(BOF3_ABI_CALL* unpin)(bof3_asset_pin_t* pin);
    uint64_t(BOF3_ABI_CALL* get_generation)(const bof3_asset_pin_t* pin);
    bof3_status_t(BOF3_ABI_CALL* resolve_semantic)(const bof3_asset_pin_t* pin,
                                                   bof3_asset_namespace_t asset_ns,
                                                   bof3_str_view_t logical_id,
                                                   bof3_semantic_hit_t* out_hit);
    bof3_status_t(BOF3_ABI_CALL* read_semantic)(const bof3_asset_pin_t* pin,
                                                const bof3_semantic_hit_t* hit,
                                                bof3_mut_bytes_view_t out_data,
                                                size_t* out_required);
    bof3_status_t(BOF3_ABI_CALL* get_material)(const bof3_asset_pin_t* pin,
                                               bof3_str_view_t logical_id,
                                               bof3_material_doc_t* out_doc,
                                               bof3_diagnostic_t* out_diag);
    bof3_status_t(BOF3_ABI_CALL* get_mesh)(const bof3_asset_pin_t* pin,
                                           bof3_str_view_t logical_id,
                                           bof3_mesh_doc_t* out_doc,
                                           bof3_diagnostic_t* out_diag);
    bof3_status_t(BOF3_ABI_CALL* get_vfx)(const bof3_asset_pin_t* pin,
                                          bof3_str_view_t logical_id,
                                          bof3_vfx_doc_t* out_doc,
                                          bof3_diagnostic_t* out_diag);
    bof3_status_t(BOF3_ABI_CALL* get_provenance)(const bof3_asset_pin_t* pin,
                                                 bof3_asset_namespace_t asset_ns,
                                                 bof3_str_view_t logical_id,
                                                 bof3_provenance_entry_t* out_entries,
                                                 size_t entry_capacity,
                                                 size_t* out_required);
    uint64_t(BOF3_ABI_CALL* subscribe)(bof3_asset_store_t* store,
                                       bof3_asset_change_fn callback,
                                       void* userdata);
    void(BOF3_ABI_CALL* unsubscribe)(bof3_asset_store_t* store, uint64_t token);
} bof3_asset_override_api_t;

#ifdef __cplusplus
}
#endif
