#include <bof3/abi/modern.h>

#if defined(BOF3_SECTOR_LAYOUT_ISO_2048) || defined(BOF3_TIM_SPEC_CF_BIT) || defined(BOF3_ADPCM_BLOCK_BYTES) ||        \
    defined(BOF3_MEMCARD_IMAGE_BYTES)
  #error "modern codecs C11 test must not expose quarantined legacy tokens"
#endif

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK_ASSERT(cond)                                                                                             \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                      \
            abort();                                                                                                   \
        }                                                                                                              \
    } while (0)

static bof3_str_view_t make_str(const char* s) {
    bof3_str_view_t v;
    v.data = s;
    v.size = strlen(s);
    return v;
}

typedef struct mem_source {
    const uint8_t* data;
    size_t size;
} mem_source_t;

static bof3_status_t BOF3_ABI_CALL mem_read_at(void* userdata, uint64_t offset, uint8_t* out_data, size_t size,
                                               size_t* out_read) {
    const mem_source_t* src = (const mem_source_t*)userdata;
    if (offset > (uint64_t)src->size) return BOF3_STATUS_INVALID_ARGUMENT;
    size_t avail = src->size - (size_t)offset;
    size_t take = size < avail ? size : avail;
    if (take > 0U) memcpy(out_data, src->data + (size_t)offset, take);
    *out_read = take;
    return BOF3_STATUS_OK;
}

static void put_u32(uint8_t* dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFU);
    dst[1] = (uint8_t)((v >> 8U) & 0xFFU);
    dst[2] = (uint8_t)((v >> 16U) & 0xFFU);
    dst[3] = (uint8_t)((v >> 24U) & 0xFFU);
}

static void put_u64(uint8_t* dst, uint64_t v) {
    put_u32(dst, (uint32_t)(v & 0xFFFFFFFFULL));
    put_u32(dst + 4U, (uint32_t)(v >> 32U));
}

static void test_zip_roundtrip(void) {
    bof3_archive_kind_t kind = BOF3_ARCHIVE_KIND_UNKNOWN;
    const uint8_t zip_magic[4] = {0x50U, 0x4BU, 0x03U, 0x04U};
    CHECK_ASSERT(bof3_archive_detect_kind(make_str("pack.zip"), (bof3_bytes_view_t){zip_magic, 4U}, &kind) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(kind == BOF3_ARCHIVE_KIND_ZIP);
    CHECK_ASSERT(bof3_archive_detect_kind(make_str("pack.pk4"), (bof3_bytes_view_t){zip_magic, 4U}, &kind) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(kind == BOF3_ARCHIVE_KIND_LEGACY_ALIAS);

    bof3_zip_writer_options_t wopts;
    memset(&wopts, 0, sizeof(wopts));
    wopts.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(wopts));
    wopts.default_compression = BOF3_ZIP_COMPRESSION_DEFLATE;
    bof3_zip_writer_t* writer = NULL;
    CHECK_ASSERT(bof3_zip_writer_open(&wopts, &writer) == BOF3_STATUS_OK);

    const char* p1 = "hello store payload hello store payload";
    const char* p2 = "hello deflate payload hello deflate payload";
    const char* p3 = "hello zstd payload hello zstd payload";
    CHECK_ASSERT(bof3_zip_writer_add_entry(writer, make_str("../escape.txt"),
                                           (bof3_bytes_view_t){(const uint8_t*)p1, 5U},
                                           BOF3_ZIP_COMPRESSION_STORE) == BOF3_STATUS_INVALID_ARGUMENT);
    CHECK_ASSERT(bof3_zip_writer_add_entry(writer, make_str("a.txt"),
                                           (bof3_bytes_view_t){(const uint8_t*)p1, strlen(p1)},
                                           BOF3_ZIP_COMPRESSION_STORE) == BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_zip_writer_add_entry(writer, make_str("b.txt"),
                                           (bof3_bytes_view_t){(const uint8_t*)p2, strlen(p2)},
                                           BOF3_ZIP_COMPRESSION_DEFLATE) == BOF3_STATUS_OK);
    CHECK_ASSERT(bof3_zip_writer_add_entry(writer, make_str("c.txt"),
                                           (bof3_bytes_view_t){(const uint8_t*)p3, strlen(p3)},
                                           BOF3_ZIP_COMPRESSION_ZSTD) == BOF3_STATUS_OK);

    size_t zip_size = 0U;
    bof3_mut_bytes_view_t empty = {NULL, 0U};
    CHECK_ASSERT(bof3_zip_writer_finish(writer, empty, &zip_size) == BOF3_STATUS_BUFFER_TOO_SMALL);
    CHECK_ASSERT(zip_size > 22U);
    uint8_t* zip_buf = (uint8_t*)malloc(zip_size);
    CHECK_ASSERT(zip_buf != NULL);
    bof3_mut_bytes_view_t out_zip = {zip_buf, zip_size};
    CHECK_ASSERT(bof3_zip_writer_finish(writer, out_zip, &zip_size) == BOF3_STATUS_OK);
    bof3_zip_writer_close(writer);

    mem_source_t mem = {zip_buf, zip_size};
    bof3_zip_reader_options_t ropts;
    memset(&ropts, 0, sizeof(ropts));
    ropts.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(ropts));
    ropts.flags = BOF3_ZIP_READER_FLAG_ALLOW_LEGACY_EXT;
    ropts.max_entries = 16U;
    ropts.max_entry_bytes = 4096U;
    ropts.max_total_bytes = 8192U;
    ropts.source.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(ropts.source));
    ropts.source.total_size = (uint64_t)zip_size;
    ropts.source.userdata = &mem;
    ropts.source.read_at = mem_read_at;

    bof3_zip_reader_t* reader = NULL;
    CHECK_ASSERT(bof3_zip_reader_open(&ropts, &reader) == BOF3_STATUS_OK);
    uint32_t count = 0U;
    CHECK_ASSERT(bof3_zip_reader_entry_count(reader, &count) == BOF3_STATUS_OK && count == 3U);

    const char* names[3] = {"a.txt", "b.txt", "c.txt"};
    const char* expected[3] = {p1, p2, p3};
    for (int i = 0; i < 3; ++i) {
        uint32_t idx = 0U;
        bof3_zip_entry_info_t info;
        memset(&info, 0, sizeof(info));
        info.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(info));
        CHECK_ASSERT(bof3_zip_reader_find_entry(reader, make_str(names[i]), &idx, &info) == BOF3_STATUS_OK);
        CHECK_ASSERT(info.uncompressed_size == strlen(expected[i]));
        uint8_t extract[128];
        size_t req = 0U;
        bof3_mut_bytes_view_t dst = {extract, sizeof(extract)};
        CHECK_ASSERT(bof3_zip_reader_extract_entry(reader, idx, dst, &req) == BOF3_STATUS_OK);
        CHECK_ASSERT(req == strlen(expected[i]) && memcmp(extract, expected[i], req) == 0);
    }

    ropts.max_entries = 1U;
    bof3_zip_reader_t* bad = NULL;
    CHECK_ASSERT(bof3_zip_reader_open(&ropts, &bad) != BOF3_STATUS_OK && bad == NULL);

    bof3_zip_reader_close(reader);
    free(zip_buf);
}

static void test_mod_planner(void) {
    bof3_mod_dep_t dep_b;
    memset(&dep_b, 0, sizeof(dep_b));
    dep_b.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(dep_b));
    dep_b.kind = BOF3_MOD_DEP_REQUIRED;
    dep_b.has_min_version = 1U;
    dep_b.min_version.major = 1U;
    dep_b.target_id = make_str("base");

    bof3_mod_descriptor_t mods[3];
    memset(mods, 0, sizeof(mods));
    for (int i = 0; i < 3; ++i) {
        mods[i].header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(mods[i]));
    }
    mods[0].id = make_str("child");
    mods[0].version.major = 1U;
    mods[0].dependencies = &dep_b;
    mods[0].dependency_count = 1U;

    mods[1].id = make_str("base");
    mods[1].version.major = 1U;
    mods[1].flags = BOF3_MOD_FLAG_LEGACY_ARCHIVE;

    mods[2].id = make_str("base");
    mods[2].version.major = 1U;
    mods[2].version.minor = 2U;

    bof3_mod_plan_request_t req;
    memset(&req, 0, sizeof(req));
    req.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(req));
    req.plan_flags = BOF3_MOD_PLAN_FLAG_BY_LEVEL | BOF3_MOD_PLAN_FLAG_PREFER_CANONICAL_ZIP;
    req.mods = mods;
    req.mod_count = 3U;

    bof3_mod_plan_item_t order[4];
    bof3_mod_plan_problem_t probs[2];
    size_t order_count = 0U;
    size_t prob_count = 0U;
    bof3_mod_plan_output_t out;
    memset(&out, 0, sizeof(out));
    out.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(out));
    out.order = order;
    out.order_capacity = 4U;
    out.order_count = &order_count;
    out.problems = probs;
    out.problem_capacity = 2U;
    out.problem_count = &prob_count;

    CHECK_ASSERT(bof3_mod_plan_resolve(&req, &out) == BOF3_STATUS_OK);
    CHECK_ASSERT(order_count == 2U && order[0].mod_index == 2U && order[1].mod_index == 0U);

    dep_b.has_max_version = 1U;
    dep_b.max_version.major = 1U;
    dep_b.max_version.minor = 1U;
    CHECK_ASSERT(bof3_mod_plan_resolve(&req, &out) == BOF3_STATUS_VERSION_MISMATCH);
    CHECK_ASSERT(prob_count == 1U && probs[0].status == BOF3_STATUS_VERSION_MISMATCH);

    dep_b.has_max_version = 0U;
    dep_b.kind = BOF3_MOD_DEP_INCOMPATIBLE;
    CHECK_ASSERT(bof3_mod_plan_resolve(&req, &out) == BOF3_STATUS_CONFLICT);

    bof3_mod_dep_t cyc[2];
    memset(cyc, 0, sizeof(cyc));
    cyc[0].header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(cyc[0]));
    cyc[0].kind = BOF3_MOD_DEP_REQUIRED;
    cyc[0].target_id = make_str("b");
    cyc[1].header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(cyc[1]));
    cyc[1].kind = BOF3_MOD_DEP_REQUIRED;
    cyc[1].target_id = make_str("a");
    mods[0].id = make_str("a");
    mods[0].dependencies = &cyc[0];
    mods[1].id = make_str("b");
    mods[1].flags = 0U;
    mods[1].dependencies = &cyc[1];
    mods[1].dependency_count = 1U;
    req.mod_count = 2U;
    CHECK_ASSERT(bof3_mod_plan_resolve(&req, &out) == BOF3_STATUS_CYCLE);
}

static void test_ktx2(void) {
    uint8_t ktx[120];
    memset(ktx, 0, sizeof(ktx));
    const uint8_t magic[12] = {0xABU, 0x4BU, 0x54U, 0x58U, 0x20U, 0x32U, 0x30U, 0xBBU, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
    memcpy(ktx, magic, 12U);
    put_u32(ktx + 12U, 37U); /* VK_FORMAT_R8G8B8A8_UNORM */
    put_u32(ktx + 16U, 1U);  /* typeSize */
    put_u32(ktx + 20U, 2U);  /* width */
    put_u32(ktx + 24U, 2U);  /* height */
    put_u32(ktx + 40U, 1U);  /* levelCount */
    put_u64(ktx + 80U, 104U);
    put_u64(ktx + 88U, 16U);
    put_u64(ktx + 96U, 16U);
    for (uint8_t i = 0U; i < 16U; ++i) ktx[104U + i] = (uint8_t)(i * 10U);

    bof3_ktx2_info_t info;
    memset(&info, 0, sizeof(info));
    info.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(info));
    CHECK_ASSERT(bof3_ktx2_inspect((bof3_bytes_view_t){ktx, sizeof(ktx)}, &info) == BOF3_STATUS_OK);
    CHECK_ASSERT(info.vk_format == 37U && info.width == 2U && info.height == 2U && info.level_count == 1U);

    uint8_t rgba[16];
    size_t req = 0U;
    bof3_mut_bytes_view_t scratch = {NULL, 0U};
    bof3_mut_bytes_view_t small = {NULL, 0U};
    CHECK_ASSERT(bof3_ktx2_decode_level_rgba8((bof3_bytes_view_t){ktx, sizeof(ktx)}, 0U, scratch, small, &req) ==
                 BOF3_STATUS_BUFFER_TOO_SMALL);
    CHECK_ASSERT(req == 16U);
    bof3_mut_bytes_view_t dst = {rgba, sizeof(rgba)};
    CHECK_ASSERT(bof3_ktx2_decode_level_rgba8((bof3_bytes_view_t){ktx, sizeof(ktx)}, 0U, scratch, dst, &req) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(rgba[1] == 10U && rgba[15] == 150U);
    CHECK_ASSERT(bof3_ktx2_decode_level_rgba8((bof3_bytes_view_t){ktx, sizeof(ktx)}, 3U, scratch, dst, &req) ==
                 BOF3_STATUS_NOT_FOUND);
    CHECK_ASSERT(bof3_ktx2_inspect((bof3_bytes_view_t){ktx, 16U}, &info) == BOF3_STATUS_CORRUPT_DATA);
}

static void test_glb_full(void) {
    uint8_t bin[240];
    memset(bin, 0, sizeof(bin));
    const float pos[9] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    const float nrm[9] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    const float tan[12] = {1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    const float uv[6] = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    const float shade[3] = {0.5f, 1.75f, 2.25f};
    const uint16_t joints[12] = {0U, 1U, 0U, 0U, 1U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    const float weights[12] = {0.75f, 0.25f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    const uint16_t idx[3] = {0U, 1U, 2U};
    memcpy(bin + 0U, pos, sizeof(pos));
    memcpy(bin + 36U, nrm, sizeof(nrm));
    memcpy(bin + 72U, tan, sizeof(tan));
    memcpy(bin + 120U, uv, sizeof(uv));
    memcpy(bin + 144U, shade, sizeof(shade));
    memcpy(bin + 156U, joints, sizeof(joints));
    memcpy(bin + 180U, weights, sizeof(weights));
    memcpy(bin + 228U, idx, sizeof(idx));

    const char* json =
        "{\"asset\":{\"version\":\"2.0\"},"
        "\"buffers\":[{\"byteLength\":240}],"
        "\"bufferViews\":["
        "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},"
        "{\"buffer\":0,\"byteOffset\":36,\"byteLength\":36},"
        "{\"buffer\":0,\"byteOffset\":72,\"byteLength\":48},"
        "{\"buffer\":0,\"byteOffset\":120,\"byteLength\":24},"
        "{\"buffer\":0,\"byteOffset\":144,\"byteLength\":12},"
        "{\"buffer\":0,\"byteOffset\":156,\"byteLength\":24},"
        "{\"buffer\":0,\"byteOffset\":180,\"byteLength\":48},"
        "{\"buffer\":0,\"byteOffset\":228,\"byteLength\":6}],"
        "\"accessors\":["
        "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
        "{\"bufferView\":1,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"},"
        "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
        "{\"bufferView\":3,\"componentType\":5126,\"count\":3,\"type\":\"VEC2\"},"
        "{\"bufferView\":4,\"componentType\":5126,\"count\":3,\"type\":\"SCALAR\"},"
        "{\"bufferView\":5,\"componentType\":5123,\"count\":3,\"type\":\"VEC4\"},"
        "{\"bufferView\":6,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"},"
        "{\"bufferView\":7,\"componentType\":5123,\"count\":3,\"type\":\"SCALAR\"}],"
        "\"materials\":[{\"name\":\"hero\"}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{"
        "\"POSITION\":0,\"NORMAL\":1,\"TANGENT\":2,\"TEXCOORD_0\":3,\"_SHADE\":4,\"JOINTS_0\":5,\"WEIGHTS_0\":6},"
        "\"indices\":7,\"material\":0}]}],"
        "\"nodes\":[{\"mesh\":0}]}";

    size_t json_len = strlen(json);
    size_t json_pad = (json_len + 3U) & ~3U;
    size_t total = 12U + 8U + json_pad + 8U + sizeof(bin);
    uint8_t* glb = (uint8_t*)calloc(1U, total);
    CHECK_ASSERT(glb != NULL);
    put_u32(glb, 0x46546C67U);
    put_u32(glb + 4U, 2U);
    put_u32(glb + 8U, (uint32_t)total);
    put_u32(glb + 12U, (uint32_t)json_pad);
    put_u32(glb + 16U, 0x4E4F534AU);
    memcpy(glb + 20U, json, json_len);
    for (size_t i = json_len; i < json_pad; ++i) glb[20U + i] = ' ';
    size_t bin_hdr = 20U + json_pad;
    put_u32(glb + bin_hdr, (uint32_t)sizeof(bin));
    put_u32(glb + bin_hdr + 4U, 0x004E4942U);
    memcpy(glb + bin_hdr + 8U, bin, sizeof(bin));

    bof3_mesh_info_t info;
    memset(&info, 0, sizeof(info));
    info.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(info));
    bof3_diagnostic_t diag;
    memset(&diag, 0, sizeof(diag));
    CHECK_ASSERT(bof3_mesh_inspect_glb((bof3_bytes_view_t){glb, total}, &info, &diag) == BOF3_STATUS_OK);
    CHECK_ASSERT(info.vertex_count == 3U && info.index_count == 3U && info.primitive_count == 1U);
    CHECK_ASSERT((info.vertex_flags & BOF3_MESH_VERTEX_HAS_SHADE) != 0U);
    CHECK_ASSERT((info.vertex_flags & BOF3_MESH_VERTEX_HAS_TANGENT) != 0U);
    CHECK_ASSERT((info.vertex_flags & BOF3_MESH_VERTEX_HAS_SKINNING) != 0U);

    bof3_mesh_doc_t doc;
    memset(&doc, 0, sizeof(doc));
    doc.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(doc));
    size_t req = 0U;
    bof3_mut_bytes_view_t empty = {NULL, 0U};
    CHECK_ASSERT(bof3_mesh_decode_glb((bof3_bytes_view_t){glb, total}, empty, empty, &req, &doc, &diag) ==
                 BOF3_STATUS_BUFFER_TOO_SMALL);
    uint8_t* buf = (uint8_t*)malloc(req);
    CHECK_ASSERT(buf != NULL);
    bof3_mut_bytes_view_t dst = {buf, req};
    CHECK_ASSERT(bof3_mesh_decode_glb((bof3_bytes_view_t){glb, total}, empty, dst, &req, &doc, &diag) ==
                 BOF3_STATUS_OK);
    CHECK_ASSERT(doc.shade != NULL && fabsf(doc.shade[1] - 1.75f) < 1e-5f && fabsf(doc.shade[2] - 2.25f) < 1e-5f);
    CHECK_ASSERT(doc.indices[2] == 2U);
    free(buf);
    free(glb);
}

static void test_vfx_validate(void) {
    bof3_vfx_phase_t phase;
    memset(&phase, 0, sizeof(phase));
    phase.trigger = BOF3_VFX_TRIGGER_IMPACT;
    phase.emitter_kind = BOF3_VFX_EMITTER_FLIPBOOK;
    phase.particle_count = 32U;
    phase.ribbon_segments = 16U;
    phase.light_intensity = 0.12f;
    phase.hitstop_ms = 83U;
    phase.camera_trauma = 0.25f;
    phase.texture = make_str("assets/textures/ember.ktx2");

    bof3_vfx_doc_t doc;
    memset(&doc, 0, sizeof(doc));
    doc.header = bof3_abi_header_init(BOF3_SDK_ABI_VERSION, (uint32_t)sizeof(doc));
    doc.schema = 1U;
    doc.duration_ms = 900U;
    doc.phases = &phase;
    doc.phase_count = 1U;

    bof3_diagnostic_t diag;
    memset(&diag, 0, sizeof(diag));
    CHECK_ASSERT(bof3_vfx_validate(&doc, NULL, &diag) == BOF3_STATUS_OK);

    phase.hitstop_ms = 900U;
    CHECK_ASSERT(bof3_vfx_validate(&doc, NULL, &diag) == BOF3_STATUS_INVALID_ARGUMENT);
    phase.hitstop_ms = 83U;
    phase.texture = make_str("../bad.ktx2");
    CHECK_ASSERT(bof3_vfx_validate(&doc, NULL, &diag) == BOF3_STATUS_INVALID_ARGUMENT);
}

int main(void) {
    CHECK_ASSERT(bof3_sdk_abi_version() == BOF3_SDK_ABI_VERSION);
    CHECK_ASSERT(strcmp(bof3_sdk_status_name(BOF3_STATUS_DISABLED), "disabled") == 0);
    test_zip_roundtrip();
    test_mod_planner();
    test_ktx2();
    test_glb_full();
    test_vfx_validate();
    printf("SDK_CODECS_C11_OK version=%u.%u.%u\n", bof3_abi_version_major(bof3_sdk_abi_version()),
           bof3_abi_version_minor(bof3_sdk_abi_version()), bof3_abi_version_patch(bof3_sdk_abi_version()));
    return 0;
}
