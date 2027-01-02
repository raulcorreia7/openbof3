#pragma once

/* Pure C11 ABI primitives for the modern generic SDK.
 * Headers in bof3/abi/ include only <stddef.h>, <stdint.h>, and sibling
 * bof3/abi/ headers, expose no STL/RTTI/exceptions, omit boolean types from
 * structs, and use explicit padding so layout matches across C11, C++23,
 * Rust bindgen, Python ctypes, and Emscripten WASM. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#if defined(_WIN32)
#if defined(BOF3_ABI_BUILD_SHARED)
#define BOF3_ABI_EXPORT __declspec(dllexport)
#elif defined(BOF3_ABI_USE_SHARED)
#define BOF3_ABI_EXPORT __declspec(dllimport)
#else
#define BOF3_ABI_EXPORT
#endif
#define BOF3_ABI_CALL __cdecl
#elif defined(__GNUC__) || defined(__clang__)
#define BOF3_ABI_EXPORT __attribute__((visibility("default")))
#define BOF3_ABI_CALL
#else
#define BOF3_ABI_EXPORT
#define BOF3_ABI_CALL
#endif

#define BOF3_ABI_MAJOR_SHIFT 16U
#define BOF3_ABI_MINOR_SHIFT 8U
#define BOF3_ABI_MAJOR_MASK 0xFFFF0000U
#define BOF3_ABI_MINOR_MASK 0x0000FF00U
#define BOF3_ABI_PATCH_MASK 0x000000FFU

#define BOF3_ABI_MAKE_VERSION(major, minor, patch)                                   \
    (((uint32_t)(major) << BOF3_ABI_MAJOR_SHIFT) |                                   \
     ((uint32_t)(minor) << BOF3_ABI_MINOR_SHIFT) | (uint32_t)(patch))

#define BOF3_SDK_ABI_VERSION_MAJOR 1U
#define BOF3_SDK_ABI_VERSION_MINOR 1U
#define BOF3_SDK_ABI_VERSION_PATCH 0U
#define BOF3_SDK_ABI_VERSION                                                         \
    BOF3_ABI_MAKE_VERSION(BOF3_SDK_ABI_VERSION_MAJOR, BOF3_SDK_ABI_VERSION_MINOR,    \
                          BOF3_SDK_ABI_VERSION_PATCH)

/* Wire-compatible with abi_header_t in core/abi.h. Always placed at offset 0. */
typedef struct bof3_abi_header
{
    uint32_t abi_version;
    uint32_t struct_size;
} bof3_abi_header_t;

/* Values 0..10 match abi_status_t in core/abi.h. */
typedef int32_t bof3_status_t;

#define BOF3_STATUS_OK ((bof3_status_t)0)
#define BOF3_STATUS_INVALID_ARGUMENT ((bof3_status_t)1)
#define BOF3_STATUS_INVALID_STATE ((bof3_status_t)2)
#define BOF3_STATUS_OUT_OF_MEMORY ((bof3_status_t)3)
#define BOF3_STATUS_BUFFER_TOO_SMALL ((bof3_status_t)4)
#define BOF3_STATUS_NOT_FOUND ((bof3_status_t)5)
#define BOF3_STATUS_IO_ERROR ((bof3_status_t)6)
#define BOF3_STATUS_UNSUPPORTED ((bof3_status_t)7)
#define BOF3_STATUS_CORRUPT_DATA ((bof3_status_t)8)
#define BOF3_STATUS_INTERNAL_ERROR ((bof3_status_t)9)
#define BOF3_STATUS_CANCELLED ((bof3_status_t)10)
#define BOF3_STATUS_CONFLICT ((bof3_status_t)11)
#define BOF3_STATUS_CYCLE ((bof3_status_t)12)
#define BOF3_STATUS_VERSION_MISMATCH ((bof3_status_t)13)
#define BOF3_STATUS_DISABLED ((bof3_status_t)14)

/* Values 0..4 match abi_severity_t in core/abi.h. */
typedef uint32_t bof3_severity_t;

#define BOF3_SEVERITY_TRACE ((bof3_severity_t)0U)
#define BOF3_SEVERITY_DEBUG ((bof3_severity_t)1U)
#define BOF3_SEVERITY_INFO ((bof3_severity_t)2U)
#define BOF3_SEVERITY_WARN ((bof3_severity_t)3U)
#define BOF3_SEVERITY_ERROR ((bof3_severity_t)4U)

typedef struct bof3_bytes_view
{
    const uint8_t* data;
    size_t size;
} bof3_bytes_view_t;

typedef struct bof3_mut_bytes_view
{
    uint8_t* data;
    size_t size;
} bof3_mut_bytes_view_t;

typedef struct bof3_str_view
{
    const char* data;
    size_t size;
} bof3_str_view_t;

/* Borrowed diagnostic views remain valid for the duration of the caller
 * scratch buffer or owning pinned snapshot. */
typedef struct bof3_diagnostic
{
    bof3_abi_header_t header;
    bof3_severity_t severity;
    bof3_status_t status;
    uint32_t source_line;
    uint32_t source_column;
    uint64_t correlation_id;
    bof3_str_view_t message;
    bof3_str_view_t source_file;
    bof3_str_view_t layer_id;
} bof3_diagnostic_t;

/* Optional caller-supplied allocator used only by opaque streaming handles. */
typedef struct bof3_abi_allocator
{
    bof3_abi_header_t header;
    void* userdata;
    void*(BOF3_ABI_CALL* allocate)(void* userdata, size_t size, size_t alignment);
    void*(BOF3_ABI_CALL* reallocate)(void* userdata, void* ptr, size_t size, size_t alignment);
    void(BOF3_ABI_CALL* release)(void* userdata, void* ptr);
} bof3_abi_allocator_t;

/* Random-access borrowed byte source callback (file, mmap, OPFS File.slice, HTTP range). */
typedef bof3_status_t(BOF3_ABI_CALL* bof3_read_at_fn)(void* userdata, uint64_t offset,
                                                      uint8_t* out_data, size_t size,
                                                      size_t* out_read);

typedef struct bof3_byte_reader
{
    bof3_abi_header_t header;
    uint64_t total_size;
    void* userdata;
    bof3_read_at_fn read_at;
} bof3_byte_reader_t;

static inline uint32_t bof3_abi_version_major(uint32_t version)
{
    return (version & BOF3_ABI_MAJOR_MASK) >> BOF3_ABI_MAJOR_SHIFT;
}

static inline uint32_t bof3_abi_version_minor(uint32_t version)
{
    return (version & BOF3_ABI_MINOR_MASK) >> BOF3_ABI_MINOR_SHIFT;
}

static inline uint32_t bof3_abi_version_patch(uint32_t version)
{
    return version & BOF3_ABI_PATCH_MASK;
}

static inline bof3_abi_header_t bof3_abi_header_init(uint32_t version, uint32_t struct_size)
{
    bof3_abi_header_t header;
    header.abi_version = version;
    header.struct_size = struct_size;
    return header;
}

static inline int32_t bof3_abi_header_compatible(const bof3_abi_header_t* header,
                                                 uint32_t expected_version, uint32_t minimum_size)
{
    if (header == NULL)
    {
        return 0;
    }
    if (bof3_abi_version_major(header->abi_version) != bof3_abi_version_major(expected_version))
    {
        return 0;
    }
    if (header->struct_size < minimum_size ||
        header->struct_size < (uint32_t)sizeof(bof3_abi_header_t))
    {
        return 0;
    }
    return 1;
}

BOF3_ABI_EXPORT uint32_t BOF3_ABI_CALL bof3_sdk_abi_version(void);
BOF3_ABI_EXPORT const char* BOF3_ABI_CALL bof3_sdk_status_name(bof3_status_t status);

#ifdef __cplusplus
}
#endif
