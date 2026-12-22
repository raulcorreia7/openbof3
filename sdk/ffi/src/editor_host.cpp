#include <engine/client/dev_console.hpp>
#include <engine/client/dev_inspector.hpp>
#include <engine/client/platform.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/jobs.hpp>
#include <engine/core/log.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/vfs.hpp>
#include <engine/sim/components.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/reflection.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>
#include <foundation/base/scalars.hpp>
#include <openbof/editor_host.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <simdjson.h>
#include <span>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

using namespace foundation::scalars;

namespace {

using engine::client::DevConsole;
using engine::client::DevFrameStats;
using engine::client::DevInspector;
using engine::client::DevInspectorSnapshot;
using engine::client::make_polling_file_watcher;
using engine::client::parse_dev_inspector_tab;
using engine::core::AssetStore;
using engine::core::IFileWatcher;
using engine::core::JobSystem;
using engine::core::LogLevel;
using engine::core::RngHub;
using engine::core::Str;
using engine::core::StrId;
using engine::core::StrView;
using engine::core::literals::operator""_id;
using engine::sim::BlendMode;
using engine::sim::FieldDesc;
using engine::sim::FieldKind;
using engine::sim::GameHost;
using engine::sim::HostBridge;
using engine::sim::InputSnapshot;
using engine::sim::ModSources;
using engine::sim::Parent;
using engine::sim::ReflectionCatalog;
using engine::sim::RenderFrameOutput;
using engine::sim::RenderImage;
using engine::sim::RenderQuad2D;
using engine::sim::RenderTriangle;
using engine::sim::SchemaDesc;
using engine::sim::SimWorld;
using engine::sim::Transform;
using engine::sim::Vec3;
using engine::sim::Vec4;
using engine::sim::WorldSnapshotBinary;
using engine::vfs::AsyncVfs;
using Clock = std::chrono::steady_clock;

constexpr u32 kMaxViewportDim = 16384u;
constexpr u64 kDefaultRngSeed = 0xED17'0001ULL;
constexpr f64 kDefaultFixedDtSec = 1.0 / 60.0;
constexpr f64 kMaxDtSec = 1.0;
constexpr usize kInitialDrawReserve = 256u;
constexpr StrView kTransformName = "Transform";
constexpr StrId kTransformId = "Transform"_id;

template <typename Fn> openbof_editor_status_t guard(Fn&& fn) noexcept {
    try {
        return fn();
    } catch (...) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
}

[[nodiscard]] bool is_valid_mode_u32(u32 raw) noexcept {
    return raw <= static_cast<u32>(OPENBOF_EDITOR_MODE_STEPPING);
}

[[nodiscard]] bool is_valid_transition(openbof_editor_mode_t from, openbof_editor_mode_t to) noexcept {
    if (from == OPENBOF_EDITOR_MODE_EDIT) {
        return to == OPENBOF_EDITOR_MODE_EDIT || to == OPENBOF_EDITOR_MODE_PLAYING;
    }
    return is_valid_mode_u32(static_cast<u32>(to));
}

[[nodiscard]] StrView mode_name(openbof_editor_mode_t mode) noexcept {
    switch (mode) {
    case OPENBOF_EDITOR_MODE_EDIT:
        return "edit";
    case OPENBOF_EDITOR_MODE_PLAYING:
        return "playing";
    case OPENBOF_EDITOR_MODE_PAUSED:
        return "paused";
    case OPENBOF_EDITOR_MODE_STEPPING:
        return "stepping";
    }
    return "unknown";
}

[[nodiscard]] bool parse_mode_name(StrView name, openbof_editor_mode_t& out) noexcept {
    if (name == "edit") {
        out = OPENBOF_EDITOR_MODE_EDIT;
        return true;
    }
    if (name == "play" || name == "playing") {
        out = OPENBOF_EDITOR_MODE_PLAYING;
        return true;
    }
    if (name == "pause" || name == "paused") {
        out = OPENBOF_EDITOR_MODE_PAUSED;
        return true;
    }
    if (name == "step" || name == "stepping") {
        out = OPENBOF_EDITOR_MODE_STEPPING;
        return true;
    }
    return false;
}

[[nodiscard]] bool parse_u64_arg(StrView text, u64& out) noexcept {
    if (text.empty()) return false;
    u64 value = 0u;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const u64 digit = static_cast<u64>(c - '0');
        if (value > (std::numeric_limits<u64>::max() - digit) / 10u) return false;
        value = value * 10u + digit;
    }
    out = value;
    return true;
}

[[nodiscard]] openbof_editor_status_t write_string_out(StrView text, char* out_buf, usize cap,
                                                       usize* out_written) noexcept {
    if (!out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    const usize needed = text.size() + 1u;
    *out_written = needed;
    if (!out_buf) {
        return OPENBOF_EDITOR_STATUS_OK;
    }
    if (cap < needed) {
        return OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL;
    }
    if (!text.empty()) {
        std::memcpy(out_buf, text.data(), text.size());
    }
    out_buf[text.size()] = '\0';
    return OPENBOF_EDITOR_STATUS_OK;
}

[[nodiscard]] bool rgba_byte_size(u32 width, u32 height, usize& out_bytes) noexcept {
    if (width == 0u || height == 0u || width > kMaxViewportDim || height > kMaxViewportDim) {
        return false;
    }
    const u64 pixels = static_cast<u64>(width) * static_cast<u64>(height);
    if (pixels > static_cast<u64>(std::numeric_limits<usize>::max() / 4u)) {
        return false;
    }
    out_bytes = static_cast<usize>(pixels * 4u);
    return true;
}

[[nodiscard]] u8 clamp_byte(f32 v) noexcept {
    const f32 clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<u8>(std::lround(clamped * 255.0f));
}

void blend_pixel_rgba(u8* dst, f32 sr, f32 sg, f32 sb, f32 sa, BlendMode mode) noexcept {
    const f32 a = std::clamp(sa, 0.0f, 1.0f);
    if (a <= 0.0f && mode != BlendMode::Alpha) return;
    const f32 dr = static_cast<f32>(dst[0]) / 255.0f;
    const f32 dg = static_cast<f32>(dst[1]) / 255.0f;
    const f32 db = static_cast<f32>(dst[2]) / 255.0f;
    const f32 da = static_cast<f32>(dst[3]) / 255.0f;

    switch (mode) {
    case BlendMode::Alpha:
        dst[0] = clamp_byte(sr * a + dr * (1.0f - a));
        dst[1] = clamp_byte(sg * a + dg * (1.0f - a));
        dst[2] = clamp_byte(sb * a + db * (1.0f - a));
        dst[3] = clamp_byte(a + da * (1.0f - a));
        return;
    case BlendMode::Additive:
        dst[0] = clamp_byte(dr + sr * a);
        dst[1] = clamp_byte(dg + sg * a);
        dst[2] = clamp_byte(db + sb * a);
        dst[3] = clamp_byte(std::max(da, a));
        return;
    case BlendMode::QuarterAdditive: {
        const f32 q = a * 0.25f;
        dst[0] = clamp_byte(dr + sr * q);
        dst[1] = clamp_byte(dg + sg * q);
        dst[2] = clamp_byte(db + sb * q);
        dst[3] = clamp_byte(std::max(da, q));
        return;
    }
    case BlendMode::Subtractive:
        dst[0] = clamp_byte(dr - sr * a);
        dst[1] = clamp_byte(dg - sg * a);
        dst[2] = clamp_byte(db - sb * a);
        dst[3] = clamp_byte(std::max(da, a));
        return;
    }
}

void raster_clear(u8* out, usize pixel_count, const Vec4& color) noexcept {
    const u8 r = clamp_byte(color.x);
    const u8 g = clamp_byte(color.y);
    const u8 b = clamp_byte(color.z);
    const u8 a = clamp_byte(color.w);
    for (usize i = 0u; i < pixel_count; ++i) {
        u8* dst = out + i * 4u;
        dst[0] = r;
        dst[1] = g;
        dst[2] = b;
        dst[3] = a;
    }
}

struct PixelBounds {
    u32 x0 = 0u;
    u32 y0 = 0u;
    u32 x1 = 0u;
    u32 y1 = 0u;
    bool empty = true;
};

[[nodiscard]] PixelBounds rect_bounds(f32 x, f32 y, f32 w, f32 h, u32 vp_w, u32 vp_h) noexcept {
    if (w <= 0.0f || h <= 0.0f || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h)) {
        return {};
    }
    const f32 fx0 = std::clamp(x * static_cast<f32>(vp_w), 0.0f, static_cast<f32>(vp_w));
    const f32 fy0 = std::clamp(y * static_cast<f32>(vp_h), 0.0f, static_cast<f32>(vp_h));
    const f32 fx1 = std::clamp((x + w) * static_cast<f32>(vp_w), 0.0f, static_cast<f32>(vp_w));
    const f32 fy1 = std::clamp((y + h) * static_cast<f32>(vp_h), 0.0f, static_cast<f32>(vp_h));
    const auto x0 = static_cast<u32>(fx0);
    const auto y0 = static_cast<u32>(fy0);
    const auto x1 = static_cast<u32>(fx1);
    const auto y1 = static_cast<u32>(fy1);
    return PixelBounds{x0, y0, x1, y1, x1 <= x0 || y1 <= y0};
}

void raster_quad(u8* out, u32 vp_w, u32 vp_h, const RenderQuad2D& q) noexcept {
    const PixelBounds b = rect_bounds(q.x, q.y, q.w, q.h, vp_w, vp_h);
    if (b.empty) return;
    for (u32 y = b.y0; y < b.y1; ++y) {
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * 4u;
        for (u32 x = b.x0; x < b.x1; ++x) {
            blend_pixel_rgba(row + static_cast<usize>(x) * 4u, q.rgba.x, q.rgba.y, q.rgba.z, q.rgba.w, q.blend);
        }
    }
}

void raster_image(u8* out, u32 vp_w, u32 vp_h, const RenderImage& img) noexcept {
    if (img.width == 0u || img.height == 0u) return;
    const usize expected = static_cast<usize>(img.width) * static_cast<usize>(img.height) * 4u;
    const auto src_bytes = img.view.empty() ? std::span<const std::byte>{img.rgba} : img.view;
    if (src_bytes.size() < expected) return;
    const PixelBounds b = rect_bounds(img.x, img.y, img.w, img.h, vp_w, vp_h);
    if (b.empty) return;

    const f32 inv_dst_w = 1.0f / (img.w * static_cast<f32>(vp_w));
    const f32 inv_dst_h = 1.0f / (img.h * static_cast<f32>(vp_h));
    const f32 origin_x = img.x * static_cast<f32>(vp_w);
    const f32 origin_y = img.y * static_cast<f32>(vp_h);

    for (u32 y = b.y0; y < b.y1; ++y) {
        const f32 v = std::clamp((static_cast<f32>(y) + 0.5f - origin_y) * inv_dst_h, 0.0f, 0.99999f);
        const auto sy = static_cast<u32>(v * static_cast<f32>(img.height));
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * 4u;
        for (u32 x = b.x0; x < b.x1; ++x) {
            const f32 u = std::clamp((static_cast<f32>(x) + 0.5f - origin_x) * inv_dst_w, 0.0f, 0.99999f);
            const auto sx = static_cast<u32>(u * static_cast<f32>(img.width));
            const usize si = (static_cast<usize>(sy) * static_cast<usize>(img.width) + static_cast<usize>(sx)) * 4u;
            const auto sr = static_cast<f32>(static_cast<u8>(src_bytes[si])) / 255.0f;
            const auto sg = static_cast<f32>(static_cast<u8>(src_bytes[si + 1u])) / 255.0f;
            const auto sb = static_cast<f32>(static_cast<u8>(src_bytes[si + 2u])) / 255.0f;
            const auto sa = static_cast<f32>(static_cast<u8>(src_bytes[si + 3u])) / 255.0f;
            blend_pixel_rgba(row + static_cast<usize>(x) * 4u, sr, sg, sb, sa, BlendMode::Alpha);
        }
    }
}

[[nodiscard]] f32 edge_fn(f32 ax, f32 ay, f32 bx, f32 by, f32 px, f32 py) noexcept {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void raster_triangle(u8* out, u32 vp_w, u32 vp_h, const RenderTriangle& tri) noexcept {
    const f32 ax = tri.a.x * static_cast<f32>(vp_w);
    const f32 ay = tri.a.y * static_cast<f32>(vp_h);
    const f32 bx = tri.b.x * static_cast<f32>(vp_w);
    const f32 by = tri.b.y * static_cast<f32>(vp_h);
    const f32 cx = tri.c.x * static_cast<f32>(vp_w);
    const f32 cy = tri.c.y * static_cast<f32>(vp_h);
    const f32 area = edge_fn(ax, ay, bx, by, cx, cy);
    if (std::abs(area) <= 1e-6f || !std::isfinite(area)) return;

    const f32 min_x = std::clamp(std::min({ax, bx, cx}), 0.0f, static_cast<f32>(vp_w));
    const f32 max_x = std::clamp(std::max({ax, bx, cx}) + 1.0f, 0.0f, static_cast<f32>(vp_w));
    const f32 min_y = std::clamp(std::min({ay, by, cy}), 0.0f, static_cast<f32>(vp_h));
    const f32 max_y = std::clamp(std::max({ay, by, cy}) + 1.0f, 0.0f, static_cast<f32>(vp_h));
    const f32 inv_area = 1.0f / area;
    const Vec4& cb = tri.has_vertex_colors ? tri.rgba_b : tri.rgba;
    const Vec4& cc = tri.has_vertex_colors ? tri.rgba_c : tri.rgba;

    for (u32 y = static_cast<u32>(min_y); y < static_cast<u32>(max_y); ++y) {
        const f32 py = static_cast<f32>(y) + 0.5f;
        u8* row = out + static_cast<usize>(y) * static_cast<usize>(vp_w) * 4u;
        for (u32 x = static_cast<u32>(min_x); x < static_cast<u32>(max_x); ++x) {
            const f32 px = static_cast<f32>(x) + 0.5f;
            const f32 w0 = edge_fn(bx, by, cx, cy, px, py) * inv_area;
            const f32 w1 = edge_fn(cx, cy, ax, ay, px, py) * inv_area;
            const f32 w2 = edge_fn(ax, ay, bx, by, px, py) * inv_area;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            const f32 r = tri.rgba.x * w0 + cb.x * w1 + cc.x * w2;
            const f32 g = tri.rgba.y * w0 + cb.y * w1 + cc.y * w2;
            const f32 b = tri.rgba.z * w0 + cb.z * w1 + cc.z * w2;
            const f32 a = tri.rgba.w * w0 + cb.w * w1 + cc.w * w2;
            blend_pixel_rgba(row + static_cast<usize>(x) * 4u, r, g, b, a, tri.blend);
        }
    }
}

[[nodiscard]] SchemaDesc make_transform_schema() {
    SchemaDesc schema{};
    schema.type_id = kTransformId;
    schema.name = Str{kTransformName};
    schema.size = sizeof(Transform);
    schema.align = alignof(Transform);
    schema.fields = {
        FieldDesc{"position", "position"_id, offsetof(Transform, position), sizeof(Vec3), FieldKind::Vec3},
        FieldDesc{"rotation", "rotation"_id, offsetof(Transform, rotation), sizeof(engine::sim::Quat), FieldKind::Quat},
        FieldDesc{"scale", "scale"_id, offsetof(Transform, scale), sizeof(Vec3), FieldKind::Vec3},
    };
    schema.layout_hash = engine::sim::compute_schema_hash(schema);
    return schema;
}

[[nodiscard]] Str json_escape(StrView s) {
    Str out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out.push_back(c);
            break;
        }
    }
    return out;
}

[[nodiscard]] usize live_entity_count(const SimWorld& world) noexcept {
    const auto* storage = world.registry().storage<entt::entity>();
    return storage ? storage->free_list() : 0u;
}

[[nodiscard]] std::vector<entt::entity> sorted_live_entities(const SimWorld& world) {
    std::vector<entt::entity> out;
    const auto view = world.registry().view<entt::entity>();
    out.reserve(live_entity_count(world));
    for (const entt::entity e : view) {
        out.push_back(e);
    }
    std::ranges::sort(out, [](entt::entity a, entt::entity b) {
        return static_cast<u64>(entt::to_integral(a)) < static_cast<u64>(entt::to_integral(b));
    });
    return out;
}

void append_parent_fields(std::ostringstream& oss, const SimWorld& world, entt::entity e) {
    const auto* parent = world.registry().try_get<Parent>(e);
    if (!parent || parent->parent == entt::null) {
        oss << R"("parent":null,"depth":0)";
        return;
    }
    oss << "\"parent\":" << static_cast<u64>(entt::to_integral(parent->parent)) << ",\"depth\":" << parent->depth;
}

[[nodiscard]] Str format_entity_list_json(const SimWorld& world) {
    const auto entities = sorted_live_entities(world);
    const auto dyn_ids = world.dynamic_storage().component_ids();
    std::ostringstream oss;
    oss << '[';
    for (usize i = 0u; i < entities.size(); ++i) {
        const entt::entity e = entities[i];
        if (i > 0u) oss << ',';
        oss << "{\"id\":" << static_cast<u64>(entt::to_integral(e)) << ',';
        append_parent_fields(oss, world, e);
        oss << ",\"components\":[";
        usize comp_idx = 0u;
        if (world.registry().all_of<Transform>(e)) {
            oss << '"' << kTransformName << '"';
            ++comp_idx;
        }
        for (const StrId id : dyn_ids) {
            if (!world.dynamic_storage().has(id, e)) continue;
            const SchemaDesc* schema = world.dynamic_storage().schema(id);
            if (!schema) continue;
            if (comp_idx > 0u) oss << ',';
            oss << '"' << json_escape(schema->name) << '"';
            ++comp_idx;
        }
        oss << "]}";
    }
    oss << ']';
    return oss.str();
}

[[nodiscard]] Str format_single_entity_json(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema) {
    const auto dyn_ids = world.dynamic_storage().component_ids();
    std::ostringstream oss;
    oss << "{\"id\":" << static_cast<u64>(entt::to_integral(e)) << ',';
    append_parent_fields(oss, world, e);
    oss << ",\"components\":{";
    usize comp_idx = 0u;
    if (const auto* tx = world.registry().try_get<Transform>(e)) {
        oss << '"' << kTransformName << "\":" << ReflectionCatalog::serialize_json(transform_schema, tx);
        ++comp_idx;
    }
    for (const StrId id : dyn_ids) {
        if (!world.dynamic_storage().has(id, e)) continue;
        const SchemaDesc* schema = world.dynamic_storage().schema(id);
        const void* ptr = world.dynamic_storage().get(id, e);
        if (!schema || !ptr) continue;
        if (comp_idx > 0u) oss << ',';
        oss << '"' << json_escape(schema->name) << "\":" << ReflectionCatalog::serialize_json(*schema, ptr);
        ++comp_idx;
    }
    oss << "}}";
    return oss.str();
}

struct StagedDynamicEdit {
    StrId type_id{};
    std::vector<std::byte> bytes;
};

[[nodiscard]] bool stage_component_edit(const SimWorld& world, entt::entity e, const SchemaDesc& transform_schema,
                                        StrView name, StrView json_text, bool& has_tx, Transform& staged_tx,
                                        std::vector<StagedDynamicEdit>& staged_dyn) {
    if (name == kTransformName) {
        if (const auto* existing = world.registry().try_get<Transform>(e)) {
            staged_tx = *existing;
        } else {
            staged_tx = Transform{};
        }
        has_tx = true;
        return ReflectionCatalog::deserialize_json(transform_schema, json_text, &staged_tx);
    }

    const auto dyn_ids = world.dynamic_storage().component_ids();
    for (const StrId id : dyn_ids) {
        const SchemaDesc* schema = world.dynamic_storage().schema(id);
        if (!schema || schema->name != name) continue;
        std::vector<std::byte> buf(schema->size);
        if (const void* existing = world.dynamic_storage().get(id, e)) {
            std::memcpy(buf.data(), existing, schema->size);
        }
        if (!ReflectionCatalog::deserialize_json(*schema, json_text, buf.data())) {
            return false;
        }
        staged_dyn.push_back(StagedDynamicEdit{id, std::move(buf)});
        return true;
    }
    return false;
}

[[nodiscard]] bool apply_entity_json(SimWorld& world, entt::entity e, const SchemaDesc& transform_schema,
                                     StrView json) {
    if (!world.registry().valid(e) || json.empty()) return false;
    const simdjson::padded_string padded{json};
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    if (parser.parse(padded).get(root) != simdjson::SUCCESS) return false;

    simdjson::dom::object components;
    if (root["components"].get_object().get(components) != simdjson::SUCCESS) return false;

    bool has_tx = false;
    Transform staged_tx{};
    std::vector<StagedDynamicEdit> staged_dyn;

    for (auto entry : components) {
        const Str serialized = simdjson::minify(entry.value);
        if (!stage_component_edit(world, e, transform_schema, entry.key, serialized, has_tx, staged_tx, staged_dyn)) {
            return false;
        }
    }

    if (has_tx) {
        world.registry().emplace_or_replace<Transform>(e, staged_tx);
    }
    for (const auto& edit : staged_dyn) {
        (void)world.dynamic_storage().emplace(edit.type_id, e, std::span<const std::byte>{edit.bytes});
    }
    return true;
}

[[nodiscard]] bool is_valid_viewport(u32 width, u32 height) noexcept {
    return width > 0u && height > 0u && width <= kMaxViewportDim && height <= kMaxViewportDim;
}

[[nodiscard]] bool is_valid_dir_list(const char* const* dirs, usize count) noexcept {
    return count == 0u || dirs != nullptr;
}

[[nodiscard]] bool validate_config(const openbof_editor_config_t* config, f64& out_fixed_dt) noexcept {
    if (!config || config->abi_version != OPENBOF_EDITOR_ABI_VERSION ||
        config->struct_size < sizeof(openbof_editor_config_t)) {
        return false;
    }
    if (!is_valid_viewport(config->width, config->height)) return false;
    if (!is_valid_dir_list(config->asset_dirs, config->asset_dir_count) ||
        !is_valid_dir_list(config->mod_dirs, config->mod_dir_count)) {
        return false;
    }

    const f64 dt = config->fixed_dt_sec == 0.0 ? kDefaultFixedDtSec : config->fixed_dt_sec;
    if (!std::isfinite(dt) || dt <= 0.0 || dt > kMaxDtSec) return false;
    out_fixed_dt = dt;
    return true;
}

struct DrawItem {
    u32 layer = 0u;
    u32 kind = 0u;
    usize index = 0u;
};

} // namespace

struct openbof_editor_host {
    JobSystem jobs{2u};
    AsyncVfs vfs{jobs};
    AssetStore assets{vfs};
    RngHub rng{kDefaultRngSeed};
    SimWorld world;
    HostBridge& bridge;
    GameHost game_host;
    DevConsole console;
    DevInspector inspector;
    SchemaDesc transform_schema;
    std::vector<std::unique_ptr<IFileWatcher>> watchers;
    std::vector<DrawItem> draw_items;
    WorldSnapshotBinary edit_snapshot{};
    bool has_edit_snapshot = false;

    Str game_module_path;
    Str shader_dir;
    openbof_editor_mode_t mode = OPENBOF_EDITOR_MODE_EDIT;
    u32 width = 0u;
    u32 height = 0u;
    f64 fixed_dt_sec = kDefaultFixedDtSec;
    u64 tick_count = 0u;
    u64 game_reloads = 0u;
    u64 mod_reloads = 0u;
    u64 asset_reloads = 0u;
    u64 shader_reloads = 0u;
    u64 last_drained_log_seq = 0u;

    openbof_editor_host(const openbof_editor_config_t& config, f64 resolved_dt)
        : bridge(world.registry().ctx().emplace<HostBridge>()), game_host(world, &jobs, &assets, nullptr, &rng),
          transform_schema(make_transform_schema()), width(config.width), height(config.height),
          fixed_dt_sec(resolved_dt) {
        world.reflection().register_schema(transform_schema);
        bridge.width = width;
        bridge.height = height;
        if (config.profile_dir && config.profile_dir[0] != '\0') {
            bridge.profile_dir = config.profile_dir;
        }
        if (config.game_module_path && config.game_module_path[0] != '\0') {
            game_module_path = config.game_module_path;
        }
        if (config.shader_dir && config.shader_dir[0] != '\0') {
            shader_dir = config.shader_dir;
            add_watcher(shader_dir);
        }
        register_dir_list(config.asset_dirs, config.asset_dir_count);
        if (config.mod_dir_count > 0u) {
            ModSources mods{};
            mods.paths.reserve(config.mod_dir_count);
            for (usize i = 0u; i < config.mod_dir_count; ++i) {
                if (config.mod_dirs[i] && config.mod_dirs[i][0] != '\0') {
                    mods.paths.emplace_back(config.mod_dirs[i]);
                    add_watcher(mods.paths.back());
                }
            }
            if (mods.paths.size() == 1u) bridge.mod_path = mods.paths.front();
            if (!mods.paths.empty()) world.registry().ctx().emplace<ModSources>(std::move(mods));
        }
        draw_items.reserve(kInitialDrawReserve);
        if ((config.flags & OPENBOF_EDITOR_CONFIG_FLAG_NO_LOG_SINK) == 0u) {
            console.attach_log_sink();
        }
        register_commands();
    }

    ~openbof_editor_host() {
        console.detach_log_sink();
        game_host.unload();
    }

    openbof_editor_host(const openbof_editor_host&) = delete;
    openbof_editor_host& operator=(const openbof_editor_host&) = delete;

    void add_watcher(StrView dir) {
        auto watcher = make_polling_file_watcher(100u);
        if (watcher && watcher->watch_directory(dir)) {
            watchers.push_back(std::move(watcher));
        }
    }

    void register_dir_list(const char* const* dirs, usize count) {
        for (usize i = 0u; i < count; ++i) {
            if (dirs[i] && dirs[i][0] != '\0') {
                add_watcher(dirs[i]);
            }
        }
    }

    [[nodiscard]] DevInspectorSnapshot inspector_snapshot() const noexcept {
        DevInspectorSnapshot snap{};
        snap.world = &world;
        snap.assets = &assets;
        snap.game_generation = game_host.reload_generation();
        snap.game_path = game_module_path;
        snap.game_reloads = game_reloads;
        snap.mod_reloads = mod_reloads;
        snap.asset_reloads = asset_reloads;
        snap.shader_reloads = shader_reloads;
        snap.paused = (mode == OPENBOF_EDITOR_MODE_PAUSED);
        snap.selected_entity = inspector.selected_entity();
        return snap;
    }

    [[nodiscard]] openbof_editor_status_t set_mode(u32 raw_mode) {
        if (!is_valid_mode_u32(raw_mode)) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        const auto next = static_cast<openbof_editor_mode_t>(raw_mode);
        if (!is_valid_transition(mode, next)) return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
        if (mode == next) return OPENBOF_EDITOR_STATUS_OK;

        if (mode == OPENBOF_EDITOR_MODE_EDIT && next == OPENBOF_EDITOR_MODE_PLAYING) {
            edit_snapshot =
                engine::sim::save_world_binary(world.registry(), &world.dynamic_storage(), &world.mod_saves());
            has_edit_snapshot = true;
        } else if (next == OPENBOF_EDITOR_MODE_EDIT && has_edit_snapshot) {
            (void)engine::sim::load_world_binary(world.registry(), edit_snapshot.bytes, &world.dynamic_storage(),
                                                 &world.mod_saves());
            edit_snapshot.bytes.clear();
            has_edit_snapshot = false;
        }
        mode = next;
        if (mode == OPENBOF_EDITOR_MODE_EDIT) {
            game_host.render_extract(bridge.present_alpha);
        }
        console.append_line(Str{"mode -> "} + Str{mode_name(mode)}, LogLevel::Info, "editor");
        return OPENBOF_EDITOR_STATUS_OK;
    }

    void run_sim_tick(f64 dt_sec) {
        const auto start = Clock::now();
        world.begin_frame(dt_sec);
        game_host.tick(dt_sec);
        world.end_frame();
        ++tick_count;
        game_host.render_extract(1.0);
        const f64 elapsed_ms = std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
        inspector.record_frame(elapsed_ms, 1u, bridge.frame.quads.size(), bridge.frame.triangles.size(),
                               bridge.frame.labels.size(), bridge.frame.images.size());
    }

    [[nodiscard]] openbof_editor_status_t tick(f64 dt_sec) {
        if (!std::isfinite(dt_sec) || dt_sec < 0.0 || dt_sec > kMaxDtSec) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        if (mode == OPENBOF_EDITOR_MODE_PLAYING) {
            run_sim_tick(dt_sec);
        } else if (mode == OPENBOF_EDITOR_MODE_STEPPING) {
            run_sim_tick(dt_sec);
            mode = OPENBOF_EDITOR_MODE_PAUSED;
        } else if (mode == OPENBOF_EDITOR_MODE_EDIT) {
            game_host.render_extract(0.0);
        }
        return OPENBOF_EDITOR_STATUS_OK;
    }

    [[nodiscard]] openbof_editor_status_t step_frame() {
        if (mode == OPENBOF_EDITOR_MODE_EDIT) {
            return OPENBOF_EDITOR_STATUS_INVALID_TRANSITION;
        }
        mode = OPENBOF_EDITOR_MODE_STEPPING;
        run_sim_tick(fixed_dt_sec);
        mode = OPENBOF_EDITOR_MODE_PAUSED;
        return OPENBOF_EDITOR_STATUS_OK;
    }

    [[nodiscard]] openbof_editor_status_t hot_reload(u32 flags) {
        if (flags == OPENBOF_EDITOR_RELOAD_NONE || (flags & ~OPENBOF_EDITOR_RELOAD_ALL) != 0u) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        if (flags == OPENBOF_EDITOR_RELOAD_GAME && !game_host.is_loaded()) {
            return OPENBOF_EDITOR_STATUS_NOT_READY;
        }
        if ((flags & OPENBOF_EDITOR_RELOAD_SHADERS) != 0u) {
            ++shader_reloads;
            inspector.record_reload_event("shaders", true, "software viewport refresh");
            console.append_line("reloaded shaders", LogLevel::Info, "reload");
        }
        if ((flags & OPENBOF_EDITOR_RELOAD_ASSETS) != 0u) {
            const usize invalidated = assets.invalidate_all();
            ++asset_reloads;
            inspector.record_reload_event("assets", true, "invalidated=" + std::to_string(invalidated));
            console.append_line("reloaded assets", LogLevel::Info, "reload");
        }
        if ((flags & OPENBOF_EDITOR_RELOAD_MODS) != 0u) {
            (void)assets.invalidate_all();
            ++mod_reloads;
            inspector.record_reload_event("mods", true, "reloaded");
            console.append_line("reloaded mods", LogLevel::Info, "reload");
        }
        if ((flags & OPENBOF_EDITOR_RELOAD_GAME) != 0u && game_host.is_loaded()) {
            const StrView target =
                game_module_path.empty() ? StrView{game_host.source_path()} : StrView{game_module_path};
            if (!game_host.reload_dynamic(target)) {
                inspector.record_reload_event("game", false, "reload rejected");
                console.append_line("game reload failed", LogLevel::Error, "reload");
                return OPENBOF_EDITOR_STATUS_LOAD_FAILED;
            }
            ++game_reloads;
            inspector.record_reload_event("game", true, "gen=" + std::to_string(game_host.reload_generation()));
            console.append_line("reloaded game module", LogLevel::Info, "reload");
        }
        return OPENBOF_EDITOR_STATUS_OK;
    }

    void collect_draw_items(const RenderFrameOutput& frame) {
        draw_items.clear();
        for (usize i = 0u; i < frame.images.size(); ++i) {
            draw_items.push_back(DrawItem{frame.images[i].layer, 0u, i});
        }
        for (usize i = 0u; i < frame.quads.size(); ++i) {
            draw_items.push_back(DrawItem{frame.quads[i].layer, 1u, i});
        }
        for (usize i = 0u; i < frame.triangles.size(); ++i) {
            draw_items.push_back(DrawItem{frame.triangles[i].layer, 2u, i});
        }
        std::ranges::sort(draw_items, [](const DrawItem& a, const DrawItem& b) {
            if (a.layer != b.layer) return a.layer < b.layer;
            if (a.kind != b.kind) return a.kind < b.kind;
            return a.index < b.index;
        });
    }

    void render_into_rgba(u8* out_rgba) {
        RenderFrameOutput& frame = bridge.frame;
        if (inspector.is_open()) inspector.draw(frame, inspector_snapshot(), width, height);
        if (console.is_open()) console.draw(frame, width, height);

        const usize pixel_count = static_cast<usize>(width) * static_cast<usize>(height);
        raster_clear(out_rgba, pixel_count, frame.clear_color);
        collect_draw_items(frame);
        for (const DrawItem& item : draw_items) {
            if (item.kind == 0u) {
                raster_image(out_rgba, width, height, frame.images[item.index]);
            } else if (item.kind == 1u) {
                raster_quad(out_rgba, width, height, frame.quads[item.index]);
            } else {
                raster_triangle(out_rgba, width, height, frame.triangles[item.index]);
            }
        }

        console.reclaim(frame);
        inspector.reclaim(frame);
    }

    [[nodiscard]] Str format_pending_logs(u64& out_high_seq) const {
        const auto entries = console.snapshot_logs(DevConsole::kMaxLogLines);
        Str out;
        out_high_seq = last_drained_log_seq;
        for (const auto& entry : entries) {
            if (entry.sequence <= last_drained_log_seq) continue;
            out += '[';
            out += entry.channel;
            out += "] ";
            out += entry.message;
            out.push_back('\n');
            out_high_seq = std::max(entry.sequence, out_high_seq);
        }
        return out;
    }

    [[nodiscard]] static u32 parse_reload_flag(StrView args, bool& out_valid) noexcept {
        out_valid = true;
        if (args.empty() || args == "all") return OPENBOF_EDITOR_RELOAD_ALL;
        if (args == "game") return OPENBOF_EDITOR_RELOAD_GAME;
        if (args == "assets") return OPENBOF_EDITOR_RELOAD_ASSETS;
        if (args == "shaders") return OPENBOF_EDITOR_RELOAD_SHADERS;
        if (args == "mods") return OPENBOF_EDITOR_RELOAD_MODS;
        out_valid = false;
        return OPENBOF_EDITOR_RELOAD_NONE;
    }

    void register_session_commands() {
        console.register_command("status", "Show mode, tick count, entities, and reloads", [this](StrView) {
            const u64 total_reloads = game_reloads + mod_reloads + asset_reloads + shader_reloads;
            return Str{"mode="} + Str{mode_name(mode)} + " ticks=" + std::to_string(tick_count) +
                   " entities=" + std::to_string(live_entity_count(world)) +
                   " reloads=" + std::to_string(total_reloads);
        });
        console.register_command("mode", "Switch editor mode [edit|play|pause|step]", [this](StrView args) -> Str {
            if (args.empty()) return Str{"mode="} + Str{mode_name(mode)};
            openbof_editor_mode_t next = OPENBOF_EDITOR_MODE_EDIT;
            if (!parse_mode_name(args, next)) return "usage: mode [edit|play|pause|step]";
            const auto st = set_mode(next);
            return st == OPENBOF_EDITOR_STATUS_OK ? (Str{"mode="} + Str{mode_name(mode)}) : Str{"invalid transition"};
        });
        console.register_command("step", "Step one simulation frame", [this](StrView) -> Str {
            return step_frame() == OPENBOF_EDITOR_STATUS_OK ? Str{"stepped"} : Str{"invalid transition"};
        });
        console.register_command("memory", "Show memory telemetry",
                                 [this](StrView) { return DevInspector::format_memory_summary(inspector_snapshot()); });
        console.register_command("inspect", "Set inspector tab", [this](StrView args) -> Str {
            if (args.empty()) {
                inspector.cycle_tab();
                return Str{"tab="} + Str{engine::client::dev_inspector_tab_name(inspector.tab())};
            }
            const auto tab = parse_dev_inspector_tab(args);
            if (!tab) return "usage: inspect [off|summary|frame|memory|entities|reload]";
            inspector.set_tab(*tab);
            return Str{"tab="} + Str{engine::client::dev_inspector_tab_name(inspector.tab())};
        });
        console.register_command("reload", "Hot-reload [all|game|assets|shaders|mods]", [this](StrView args) -> Str {
            bool valid = false;
            const u32 flags = parse_reload_flag(args, valid);
            if (!valid) return "usage: reload [all|game|assets|shaders|mods]";
            return hot_reload(flags) == OPENBOF_EDITOR_STATUS_OK ? Str{"reloaded"} : Str{"reload failed"};
        });
    }

    void register_entity_commands() {
        console.register_command("spawn", "Create an entity with default Transform", [this](StrView) -> Str {
            const entt::entity e = world.registry().create();
            world.registry().emplace<Transform>(e, Transform{});
            return std::to_string(static_cast<u64>(entt::to_integral(e)));
        });
        console.register_command("destroy", "Destroy entity <id>", [this](StrView args) -> Str {
            u64 raw = 0u;
            if (!parse_u64_arg(args, raw)) return "usage: destroy <id>";
            const auto e = static_cast<entt::entity>(raw);
            if (!world.registry().valid(e)) return "invalid entity";
            world.registry().destroy(e);
            return "destroyed " + std::to_string(raw);
        });
        console.register_command("entities", "Summarize live entities and schemas", [this](StrView) {
            return DevInspector::format_entities_summary(inspector_snapshot());
        });
        console.register_command("entity", "Inspect entity <id>", [this](StrView args) -> Str {
            u64 raw = 0u;
            if (!parse_u64_arg(args, raw)) return "usage: entity <id>";
            const auto e = static_cast<entt::entity>(raw);
            if (!world.registry().valid(e)) return "invalid entity";
            return format_single_entity_json(world, e, transform_schema);
        });
    }

    void register_commands() {
        register_session_commands();
        register_entity_commands();
    }
};

extern "C" {

u32 openbof_editor_abi_version(void) {
    return OPENBOF_EDITOR_ABI_VERSION;
}

openbof_editor_status_t openbof_editor_create(const openbof_editor_config_t* config, openbof_editor_host_t** out_host) {
    if (!out_host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_host = nullptr;
    f64 fixed_dt = kDefaultFixedDtSec;
    if (!validate_config(config, fixed_dt)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        auto host = std::make_unique<openbof_editor_host>(*config, fixed_dt);
        if (!host->game_module_path.empty()) {
            if (!host->game_host.load_dynamic(host->game_module_path)) {
                return OPENBOF_EDITOR_STATUS_LOAD_FAILED;
            }
            host->game_host.render_extract(0.0);
        }
        *out_host = host.release();
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

void openbof_editor_destroy(openbof_editor_host_t* host) {
    delete host;
}

openbof_editor_status_t openbof_editor_set_mode(openbof_editor_host_t* host, u32 mode) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->set_mode(mode); });
}

openbof_editor_status_t openbof_editor_get_mode(const openbof_editor_host_t* host, openbof_editor_mode_t* out_mode) {
    if (!host || !out_mode) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    *out_mode = host->mode;
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_tick(openbof_editor_host_t* host, f64 dt_sec) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->tick(dt_sec); });
}

openbof_editor_status_t openbof_editor_step_frame(openbof_editor_host_t* host) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->step_frame(); });
}

openbof_editor_status_t openbof_editor_hot_reload(openbof_editor_host_t* host, u32 flags) {
    if (!host) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] { return host->hot_reload(flags); });
}

openbof_editor_status_t openbof_editor_render_rgba(openbof_editor_host_t* host, u8* out_rgba, usize cap, u32* out_w,
                                                   u32* out_h) {
    if (!host || !out_w || !out_h || (!out_rgba && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    usize required = 0u;
    if (!rgba_byte_size(host->width, host->height, required)) {
        return OPENBOF_EDITOR_STATUS_INTERNAL_ERROR;
    }
    *out_w = host->width;
    *out_h = host->height;
    if (!out_rgba) {
        return OPENBOF_EDITOR_STATUS_OK;
    }
    if (cap < required) {
        return OPENBOF_EDITOR_STATUS_BUFFER_TOO_SMALL;
    }
    return guard([&] {
        host->render_into_rgba(out_rgba);
        return OPENBOF_EDITOR_STATUS_OK;
    });
}

openbof_editor_status_t openbof_editor_set_input(openbof_editor_host_t* host, const openbof_editor_input_t* input) {
    if (!host || !input) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    if (!std::isfinite(input->move_x) || !std::isfinite(input->move_y)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    host->bridge.input = InputSnapshot{input->held_mask, input->pressed_mask, input->move_x, input->move_y};
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_exec_command(openbof_editor_host_t* host, const char* cmd, char* out_buf,
                                                    usize cap, usize* out_written) {
    if (!host || !cmd || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const Str response = host->console.execute(StrView{cmd});
        return write_string_out(response, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_list_entities_json(const openbof_editor_host_t* host, char* out_buf, usize cap,
                                                          usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const Str json = format_entity_list_json(host->world);
        return write_string_out(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_get_entity_json(const openbof_editor_host_t* host, u64 entity_id, char* out_buf,
                                                       usize cap, usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        if (!host->world.registry().valid(e)) {
            return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
        }
        const Str json = format_single_entity_json(host->world, e, host->transform_schema);
        return write_string_out(json, out_buf, cap, out_written);
    });
}

openbof_editor_status_t openbof_editor_set_entity_json(openbof_editor_host_t* host, u64 entity_id, const char* json) {
    if (!host || !json) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    return guard([&] {
        const auto e = static_cast<entt::entity>(entity_id);
        return apply_entity_json(host->world, e, host->transform_schema, StrView{json})
                   ? OPENBOF_EDITOR_STATUS_OK
                   : OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    });
}

openbof_editor_status_t openbof_editor_poll_metrics(const openbof_editor_host_t* host,
                                                    openbof_editor_metrics_t* out_metrics) {
    if (!host || !out_metrics) return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    const DevFrameStats fs = host->inspector.frame_stats();
    const auto mem = host->world.memory().telemetry();
    std::memset(out_metrics, 0, sizeof(*out_metrics));
    out_metrics->frame_time_ms = fs.last_ms;
    out_metrics->avg_frame_time_ms = fs.avg_ms;
    out_metrics->tick_count = host->tick_count;
    out_metrics->entity_count = static_cast<u64>(live_entity_count(host->world));
    out_metrics->memory_bytes = static_cast<u64>(mem.frame_committed + mem.scene_committed + mem.tlsf_used);
    out_metrics->hot_reload_count = host->game_reloads + host->mod_reloads + host->asset_reloads + host->shader_reloads;
    out_metrics->game_reload_generation = host->game_host.reload_generation();
    out_metrics->viewport_width = host->width;
    out_metrics->viewport_height = host->height;
    out_metrics->mode = static_cast<u32>(host->mode);
    return OPENBOF_EDITOR_STATUS_OK;
}

openbof_editor_status_t openbof_editor_drain_logs(openbof_editor_host_t* host, char* out_buf, usize cap,
                                                  usize* out_written) {
    if (!host || !out_written || (!out_buf && cap != 0u)) {
        return OPENBOF_EDITOR_STATUS_INVALID_ARGUMENT;
    }
    return guard([&] {
        u64 high_seq = host->last_drained_log_seq;
        const Str logs = host->format_pending_logs(high_seq);
        const auto st = write_string_out(logs, out_buf, cap, out_written);
        if (st == OPENBOF_EDITOR_STATUS_OK && out_buf != nullptr) {
            host->last_drained_log_seq = high_seq;
        }
        return st;
    });
}

} // extern "C"
