#pragma once

/* Pure C11 ABI for canonical .zip mod archives (with opt-in edge support for
 * legacy-extension ZIP packs) and Factorio-style dependency planning. */

#include "bof3/abi/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct bof3_zip_reader bof3_zip_reader_t;
typedef struct bof3_zip_writer bof3_zip_writer_t;
typedef struct bof3_mod_plan bof3_mod_plan_t;

typedef int32_t bof3_archive_kind_t;

#define BOF3_ARCHIVE_KIND_UNKNOWN ((bof3_archive_kind_t)0)
#define BOF3_ARCHIVE_KIND_ZIP ((bof3_archive_kind_t)1)
#define BOF3_ARCHIVE_KIND_LEGACY_ALIAS ((bof3_archive_kind_t)2)

typedef int32_t bof3_zip_compression_t;

#define BOF3_ZIP_COMPRESSION_STORE ((bof3_zip_compression_t)0)
#define BOF3_ZIP_COMPRESSION_DEFLATE ((bof3_zip_compression_t)8)
#define BOF3_ZIP_COMPRESSION_ZSTD ((bof3_zip_compression_t)93)

typedef int32_t bof3_mod_dep_kind_t;

#define BOF3_MOD_DEP_REQUIRED ((bof3_mod_dep_kind_t)0)
#define BOF3_MOD_DEP_OPTIONAL ((bof3_mod_dep_kind_t)1)
#define BOF3_MOD_DEP_INCOMPATIBLE ((bof3_mod_dep_kind_t)2)
#define BOF3_MOD_DEP_LOAD_AFTER ((bof3_mod_dep_kind_t)3)
#define BOF3_MOD_DEP_REPLACES ((bof3_mod_dep_kind_t)4)

#define BOF3_ZIP_READER_FLAG_ALLOW_LEGACY_EXT (1U << 0)

#define BOF3_MOD_PLAN_FLAG_BY_LEVEL (1U << 0)
#define BOF3_MOD_PLAN_FLAG_PREFER_CANONICAL_ZIP (1U << 1)

#define BOF3_MOD_FLAG_META_PACK (1U << 0)
#define BOF3_MOD_FLAG_TOTAL_CONVERSION (1U << 1)
#define BOF3_MOD_FLAG_LEGACY_ARCHIVE (1U << 2)

typedef uint32_t bof3_layer_kind_t;

#define BOF3_LAYER_KIND_BASE ((bof3_layer_kind_t)0U)
#define BOF3_LAYER_KIND_PROVIDER ((bof3_layer_kind_t)1U)
#define BOF3_LAYER_KIND_PACK ((bof3_layer_kind_t)2U)
#define BOF3_LAYER_KIND_ASSETS_ONLY ((bof3_layer_kind_t)3U)
#define BOF3_LAYER_KIND_LOOSE ((bof3_layer_kind_t)4U)
#define BOF3_LAYER_KIND_DEV ((bof3_layer_kind_t)5U)

typedef uint32_t bof3_asset_namespace_t;

#define BOF3_NS_TEXTURES ((bof3_asset_namespace_t)0U)
#define BOF3_NS_SPRITES ((bof3_asset_namespace_t)1U)
#define BOF3_NS_MODELS ((bof3_asset_namespace_t)2U)
#define BOF3_NS_MATERIALS ((bof3_asset_namespace_t)3U)
#define BOF3_NS_SHADERS ((bof3_asset_namespace_t)4U)
#define BOF3_NS_SPELLS ((bof3_asset_namespace_t)5U)
#define BOF3_NS_LIGHTING ((bof3_asset_namespace_t)6U)
#define BOF3_NS_AUDIO ((bof3_asset_namespace_t)7U)
#define BOF3_NS_FONTS ((bof3_asset_namespace_t)8U)
#define BOF3_NS_UI ((bof3_asset_namespace_t)9U)
#define BOF3_NS_MOVIES ((bof3_asset_namespace_t)10U)
#define BOF3_NS_LOCALES ((bof3_asset_namespace_t)11U)
#define BOF3_NS_DATA ((bof3_asset_namespace_t)12U)
#define BOF3_NS_COUNT ((bof3_asset_namespace_t)13U)

#define BOF3_PROVENANCE_FLAG_WINNER (1U << 0)
#define BOF3_PROVENANCE_FLAG_MASKED (1U << 1)
#define BOF3_PROVENANCE_FLAG_INVALID (1U << 2)

/* Borrowed views remain valid for the duration of the caller scratch buffer
 * or owning pinned snapshot. */
typedef struct bof3_semantic_hit
{
    bof3_abi_header_t header;
    bof3_asset_namespace_t asset_ns;
    bof3_layer_kind_t layer_kind;
    int32_t priority;
    bof3_status_t status;
    uint64_t layer_generation;
    uint64_t content_hash;
    uint64_t byte_size;
    uint8_t blake3[32];
    bof3_str_view_t virtual_path;
    bof3_str_view_t extension;
    bof3_str_view_t layer_id;
} bof3_semantic_hit_t;

typedef struct bof3_provenance_entry
{
    bof3_abi_header_t header;
    bof3_layer_kind_t layer_kind;
    int32_t priority;
    uint32_t flags;
    uint32_t reserved;
    uint64_t layer_generation;
    uint64_t content_hash;
    bof3_str_view_t layer_id;
    bof3_str_view_t virtual_path;
    bof3_str_view_t channel_name;
} bof3_provenance_entry_t;

typedef struct bof3_zip_reader_options
{
    bof3_abi_header_t header;
    uint32_t flags;
    uint32_t max_entries;
    uint64_t max_entry_bytes;
    uint64_t max_total_bytes;
    bof3_byte_reader_t source;
    const bof3_abi_allocator_t* allocator;
} bof3_zip_reader_options_t;

typedef struct bof3_zip_entry_info
{
    bof3_abi_header_t header;
    bof3_zip_compression_t compression;
    uint32_t crc32;
    uint64_t compressed_size;
    uint64_t uncompressed_size;
    bof3_str_view_t path;
} bof3_zip_entry_info_t;

typedef struct bof3_zip_writer_options
{
    bof3_abi_header_t header;
    bof3_zip_compression_t default_compression;
    uint32_t flags;
    const bof3_abi_allocator_t* allocator;
} bof3_zip_writer_options_t;

typedef struct bof3_mod_semver
{
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
    uint32_t flags;
} bof3_mod_semver_t;

typedef struct bof3_mod_dep
{
    bof3_abi_header_t header;
    bof3_mod_dep_kind_t kind;
    uint32_t has_min_version;
    bof3_mod_semver_t min_version;
    uint32_t has_max_version;
    uint32_t reserved;
    bof3_mod_semver_t max_version;
    bof3_str_view_t target_id;
} bof3_mod_dep_t;

typedef struct bof3_mod_descriptor
{
    bof3_abi_header_t header;
    bof3_mod_semver_t version;
    uint32_t flags;
    uint32_t priority;
    bof3_str_view_t id;
    const bof3_mod_dep_t* dependencies;
    size_t dependency_count;
} bof3_mod_descriptor_t;

typedef struct bof3_mod_plan_item
{
    uint32_t mod_index;
    uint32_t layer_order;
} bof3_mod_plan_item_t;

typedef struct bof3_mod_plan_problem
{
    bof3_status_t status;
    uint32_t mod_index;
    uint32_t dep_index;
    uint32_t related_mod_index;
} bof3_mod_plan_problem_t;

typedef struct bof3_mod_plan_request
{
    bof3_abi_header_t header;
    uint32_t plan_flags;
    uint32_t reserved;
    const bof3_mod_descriptor_t* mods;
    size_t mod_count;
    bof3_mut_bytes_view_t scratch;
} bof3_mod_plan_request_t;

typedef struct bof3_mod_plan_output
{
    bof3_abi_header_t header;
    bof3_mod_plan_item_t* order;
    size_t order_capacity;
    size_t* order_count;
    bof3_mod_plan_problem_t* problems;
    size_t problem_capacity;
    size_t* problem_count;
} bof3_mod_plan_output_t;

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_archive_detect_kind(bof3_str_view_t filename,
                                                                     bof3_bytes_view_t prefix,
                                                                     bof3_archive_kind_t* out_kind);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_zip_reader_open(
    const bof3_zip_reader_options_t* options, bof3_zip_reader_t** out_reader);

BOF3_ABI_EXPORT void BOF3_ABI_CALL bof3_zip_reader_close(bof3_zip_reader_t* reader);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_zip_reader_entry_count(const bof3_zip_reader_t* reader, uint32_t* out_count);

/* Path view in out_info remains valid until reader is closed. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_zip_reader_entry_info(const bof3_zip_reader_t* reader, uint32_t index,
                           bof3_zip_entry_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_zip_reader_find_entry(const bof3_zip_reader_t* reader, bof3_str_view_t path,
                           uint32_t* out_index, bof3_zip_entry_info_t* out_info);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_zip_reader_extract_entry(const bof3_zip_reader_t* reader, uint32_t index,
                              bof3_mut_bytes_view_t out_data, size_t* out_required);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_zip_writer_open(
    const bof3_zip_writer_options_t* options, bof3_zip_writer_t** out_writer);

BOF3_ABI_EXPORT void BOF3_ABI_CALL bof3_zip_writer_close(bof3_zip_writer_t* writer);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_zip_writer_add_entry(bof3_zip_writer_t* writer, bof3_str_view_t path,
                          bof3_bytes_view_t payload, bof3_zip_compression_t compression);

BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL bof3_zip_writer_finish(bof3_zip_writer_t* writer,
                                                                   bof3_mut_bytes_view_t out_zip,
                                                                   size_t* out_required);

/* Resolves topological load order using caller-owned scratch and output arrays.
 * Returns BOF3_STATUS_CONFLICT, BOF3_STATUS_CYCLE, or BOF3_STATUS_VERSION_MISMATCH
 * while populating output->problems when problem_capacity > 0. */
BOF3_ABI_EXPORT bof3_status_t BOF3_ABI_CALL
bof3_mod_plan_resolve(const bof3_mod_plan_request_t* request, bof3_mod_plan_output_t* output);

#ifdef __cplusplus
}
#endif
