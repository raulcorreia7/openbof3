#include "game_host_services_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

namespace sim {

namespace {

using namespace internal;

[[nodiscard]] SceneScissorRect ToScissor(contract::ScissorRect s) noexcept {
    return {s.x, s.y, s.w, s.h, s.enabled};
}

[[nodiscard]] BlendMode ClampBlend(u8 raw) noexcept {
    return raw <= static_cast<u8>(BlendMode::QuarterAdditive) ? static_cast<BlendMode>(raw) : BlendMode::Alpha;
}

template <class Src, class Dst> void AssignDrawState(const Src& src, Dst& dst) noexcept {
    dst.texture_id = src.texture_id;
    dst.brightmap_id = src.brightmap_id;
    dst.layer = src.layer;
    dst.blend = ClampBlend(src.blend);
    dst.depth_test = src.depth_test;
    dst.depth_write = src.depth_write;
    dst.flash = src.flash;
    dst.palette_id = src.palette_id;
    dst.palette_row = src.palette_row;
    dst.abr_mode = src.abr_mode;
    dst.semi_transparent = src.semi_transparent;
    dst.scissor = ToScissor(src.scissor);
}

// Only the host-owned, previously validated vertices are a reusable snapshot. Module addresses can be recycled.
constexpr bool kPackedVertices = std::is_trivially_copyable_v<SceneVertex> &&
                                 std::is_trivially_copyable_v<contract::MeshVertex> &&
                                 sizeof(SceneVertex) == sizeof(contract::MeshVertex) &&
                                 offsetof(SceneVertex, position) == offsetof(contract::MeshVertex, position) &&
                                 offsetof(SceneVertex, uv) == offsetof(contract::MeshVertex, uv) &&
                                 offsetof(SceneVertex, color) == offsetof(contract::MeshVertex, color) &&
                                 offsetof(SceneVertex, normal) == offsetof(contract::MeshVertex, normal);

[[nodiscard]] bool CopyMeshVertices(const contract::MeshDraw& src, std::vector<SceneVertex>& vertices) {
    constexpr usize kVerticesPerBlock = 256u;
    const bool compare = kPackedVertices && vertices.size() == src.vertex_count;
    vertices.resize(src.vertex_count);
    for (usize first = 0u; first < src.vertex_count; first += kVerticesPerBlock) {
        const usize count = std::min(src.vertex_count - first, kVerticesPerBlock);
        if (compare && std::memcmp(vertices.data() + first, src.vertices + first, count * sizeof(SceneVertex)) == 0) {
            continue;
        }
        for (usize i = first; i < first + count; ++i) {
            const auto& v = src.vertices[i];
            if (!FiniteVec3(v.position) || !FiniteVec2(v.uv) || !FiniteVec3(v.normal) || !ValidColor(v.color)) {
                return false;
            }
            vertices[i] = {ToVec3(v.position), ToVec2(v.uv), ToVec4(v.color), ToVec3(v.normal)};
        }
    }
    return true;
}

[[nodiscard]] bool ValidVfxCue(const VfxCue& c) noexcept {
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.target_x) &&
           std::isfinite(c.target_y) && std::isfinite(c.target_z) && std::isfinite(c.intensity) &&
           std::isfinite(c.scale) && c.intensity >= 0.0f && c.scale >= 0.0f;
}

constexpr usize kAuraLanes = 4u;
constexpr usize kAuraW = kAuraLanes - 1u;
constexpr f32 kAuraMaxReach = 12.0f;

[[nodiscard]] bool ValidAuraVector(const f32 (&v)[kAuraLanes]) noexcept {
    constexpr f32 kMaxCoordinate = 65536.0f;
    return std::ranges::all_of(v, [](f32 x) { return std::isfinite(x) && std::abs(x) <= kMaxCoordinate; });
}

[[nodiscard]] bool ValidAuraColor(const f32 (&v)[kAuraLanes]) noexcept {
    return std::ranges::all_of(v, [](f32 x) { return x >= 0.0f && x <= 1.0f; });
}

[[nodiscard]] bool ValidAuraLayer(const ::EngineAuraLayerSample& layer) noexcept {
    if (!ValidAuraColor(layer.radiance) || !ValidAuraColor(layer.trim) || !ValidAuraVector(layer.motion) ||
        !ValidAuraVector(layer.band) || !ValidAuraVector(layer.segment) || !ValidAuraVector(layer.shape))
        return false;
    if (layer.radiance[kAuraW] == 0.0f) return true;
    constexpr f32 kLastMotif = 8.0f;
    constexpr f32 kPhaseLimit = 6.284f;
    constexpr f32 kMinReach = 2.5f;
    constexpr f32 kMinBand = 0.06f;
    const auto& m = layer.motion;
    const auto& b = layer.band;
    return m[0] >= 1.0f && m[0] <= kLastMotif && std::trunc(m[0]) == m[0] && m[1] >= 0.0f && m[1] <= kPhaseLimit &&
           m[2] >= 0.0f && m[2] <= 1.0f && m[kAuraW] >= kMinReach && m[kAuraW] <= kAuraMaxReach && b[1] >= kMinBand &&
           std::abs(b[kAuraW]) <= 1.0f && std::trunc(b[kAuraW]) == b[kAuraW];
}

[[nodiscard]] bool ValidAuraStrip(const ::EngineAuraLayerSample& layer) noexcept {
    if (layer.radiance[kAuraW] == 0.0f) return true;
    const auto& v = layer.shape;
    constexpr f32 kMinNorm2 = 0.81f;
    constexpr f32 kMaxNorm2 = 1.21f;
    const f32 n2 = v[0] * v[0] + v[1] * v[1];
    const f32 dx = layer.segment[2] - layer.segment[0];
    const f32 dy = layer.segment[kAuraW] - layer.segment[1];
    return dx * dx + dy * dy >= 1.0f && n2 >= kMinNorm2 && n2 <= kMaxNorm2 && v[2] > 0.0f && v[2] <= kAuraMaxReach &&
           v[kAuraW] >= 0.5f && v[kAuraW] <= 1.0f;
}

[[nodiscard]] bool ValidAuraSample(const AuraSample& s) noexcept {
    constexpr f32 kMaxBounceShare = 0.08f;
    if (s.abi_version != contract::kContractABIVersion || s.struct_size != sizeof(AuraSample) || s.flags != 0u ||
        s.owner == 0u || s.instance == 0u)
        return false;
    return ValidAuraVector(s.pose) && std::abs(s.pose[0]) == 1.0f && s.pose[2] >= 0.0f &&
           s.pose[2] <= kMaxBounceShare && s.pose[kAuraW] >= 0.0f && s.pose[kAuraW] <= 1.0f &&
           ValidAuraVector(s.guard[0]) && ValidAuraVector(s.guard[1]) && ValidAuraColor(s.limits) &&
           std::ranges::all_of(s.layer, ValidAuraLayer) && std::ranges::all_of(s.layer, ValidAuraStrip);
}

[[nodiscard]] bool ValidLocalLight(const LocalLight& l) noexcept {
    return std::isfinite(l.x) && std::isfinite(l.y) && std::isfinite(l.z) && std::isfinite(l.radius) &&
           std::isfinite(l.r) && std::isfinite(l.g) && std::isfinite(l.b) && std::isfinite(l.intensity) &&
           l.radius >= 0.0f && l.r >= 0.0f && l.g >= 0.0f && l.b >= 0.0f && l.intensity >= 0.0f;
}

[[nodiscard]] bool ValidShadowCaster(const ShadowCaster& c) noexcept {
    return std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.z) && std::isfinite(c.radius) &&
           std::isfinite(c.height) && std::isfinite(c.alpha) && c.radius >= 0.0f && c.height >= 0.0f &&
           c.alpha >= 0.0f && c.alpha <= 1.0f;
}

template <class T, class ValidFn>
[[nodiscard]] bool CopyValidatedPodBatch(void* host, const T* items, u32 count, std::vector<T>& (*select)(HostBridge&),
                                         ValidFn&& valid_fn) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || (count > 0u && !items)) return false;
    for (u32 i = 0u; i < count; ++i) {
        if (!valid_fn(items[i])) return false;
    }
    try {
        auto& out = select(*bridge);
        if (count == 0u) {
            out.clear();
        } else {
            out.assign(items, items + count);
        }
        return true;
    } catch (...) {
        return false;
    }
}

template <typename T, typename GetIdFn, typename GetBytesFn>
void RebuildCacheIndex(std::vector<T>& items, CachedResourceIndex& cache, GetIdFn get_id, GetBytesFn get_bytes) {
    cache.Reset();
    cache.by_id.reserve(items.size());
    cache.lru.resize(items.size());
    for (usize i = 0u; i < items.size(); ++i) {
        const auto idx = static_cast<u32>(i);
        cache.by_id[get_id(items[i])] = i;
        cache.bytes_used += get_bytes(items[i]);
        cache.PushFront(idx);
    }
}

template <typename T, typename GetIdFn, typename GetBytesFn>
void SwapEraseCacheSlot(std::vector<T>& items, CachedResourceIndex& cache, u32 victim, GetIdFn get_id,
                        GetBytesFn get_bytes) {
    const auto last = static_cast<u32>(items.size() - 1u);
    cache.Unlink(victim);
    cache.by_id.erase(get_id(items[victim]));
    cache.bytes_used -= get_bytes(items[victim]);
    if (victim != last) {
        items[victim] = std::move(items[last]);
        cache.lru[victim] = cache.lru[last];
        if (cache.lru[victim].prev != CachedResourceIndex::kInvalid) {
            cache.lru[cache.lru[victim].prev].next = victim;
        } else {
            cache.head = victim;
        }
        if (cache.lru[victim].next != CachedResourceIndex::kInvalid) {
            cache.lru[cache.lru[victim].next].prev = victim;
        } else {
            cache.tail = victim;
        }
        cache.by_id[get_id(items[victim])] = victim;
    }
    items.pop_back();
    cache.lru.pop_back();
}

void TouchCacheId(CachedResourceIndex& cache, usize item_count, u64 id) noexcept {
    if (id == 0u || cache.lru.size() != item_count) return;
    if (const auto it = cache.by_id.find(id); it != cache.by_id.end()) cache.Touch(static_cast<u32>(it->second));
}

void TouchTextureAndPalette(HostBridge& bridge, u64 tex_id, u64 brightmap_id, u64 palette_id) noexcept {
    const usize tex_count = bridge.frame.textures.size();
    TouchCacheId(bridge.texture_cache, tex_count, tex_id);
    TouchCacheId(bridge.texture_cache, tex_count, brightmap_id);
    TouchCacheId(bridge.palette_cache, bridge.frame.palettes.size(), palette_id);
}

[[nodiscard]] std::vector<byte> EvictTexturesFor(std::vector<SceneTexture>& textures, CachedResourceIndex& cache,
                                                 usize needed_bytes, usize reserved_old_bytes, bool allow_insert) {
    const auto get_id = [](const SceneTexture& t) noexcept { return t.id; };
    const auto get_bytes = [](const SceneTexture& t) noexcept { return t.rgba8.size(); };
    std::vector<byte> recycled{};
    const usize min_count = allow_insert ? 0u : 1u;
    while (textures.size() > min_count) {
        const bool over_entries = allow_insert && cache.max_entries > 0u && textures.size() >= cache.max_entries;
        const bool over_bytes =
            cache.max_bytes > 0u && (needed_bytes > cache.max_bytes ||
                                     (cache.bytes_used - reserved_old_bytes) > cache.max_bytes - needed_bytes);
        if (!over_entries && !over_bytes) break;
        const u32 victim = cache.tail;
        if (victim == CachedResourceIndex::kInvalid) break;
        if (recycled.empty()) {
            recycled = std::move(textures[victim].rgba8);
            cache.bytes_used -= recycled.size();
        }
        SwapEraseCacheSlot(textures, cache, victim, get_id, get_bytes);
    }
    return recycled;
}

template <class Src, class Dst>
bool CopyAndTouchDrawList(HostBridge* bridge, const Src* items, usize count, std::vector<Dst>& out) noexcept {
    if (!bridge || (count > 0u && !items)) return false;
    try {
        out.resize(count);
        for (usize i = 0u; i < count; ++i) {
            if (!out[i].Assign(items[i])) {
                out.clear();
                return false;
            }
            TouchTextureAndPalette(*bridge, out[i].texture_id, out[i].brightmap_id, out[i].palette_id);
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

bool SceneMesh::Assign(const contract::MeshDraw& src) {
    if ((src.vertex_count > 0 && !src.vertices) || (src.index_count > 0 && !src.indices)) return false;
    if (!CopyMeshVertices(src, vertices)) return false;
    if (src.index_count == 0u) {
        indices.clear();
    } else if (indices.size() != src.index_count ||
               std::memcmp(indices.data(), src.indices, indices.size() * sizeof(u32)) != 0) {
        indices.assign(src.indices, src.indices + src.index_count);
    }
    AssignDrawState(src, *this);
    cutout = src.cutout;
    return true;
}

bool SceneSprite::Assign(const contract::SpriteDraw& src) noexcept {
    if (!FiniteVec3(src.position) || !FiniteVec2(src.size) || !FiniteVec2(src.pivot) || !FiniteVec2(src.uv_min) ||
        !FiniteVec2(src.uv_max) || !ValidColor(src.color) || src.size.x < 0.0f || src.size.y < 0.0f) {
        return false;
    }
    position = ToVec3(src.position);
    size = ToVec2(src.size);
    pivot = ToVec2(src.pivot);
    uv_min = ToVec2(src.uv_min);
    uv_max = ToVec2(src.uv_max);
    color = ToVec4(src.color);
    AssignDrawState(src, *this);
    world_space = src.world_space;
    mirror = src.mirror;
    sprite_key_hash = src.sprite_key_hash;
    joint_u = src.joint_u;
    joint_v = src.joint_v;
    joint_size = src.joint_size;
    area_id = src.area_id;
    return true;
}

bool GameHost::CbUploadTexture(void* host, const contract::TextureUpload* texture) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !texture || texture->id == 0u || texture->width == 0u || texture->height == 0u) return false;
    const usize expected = TextureLayout(*texture).byte_count;
    if (expected == 0u || !texture->rgba8 || texture->byte_count != expected) {
        return false;
    }
    try {
        auto& textures = bridge->frame.textures;
        auto& cache = bridge->texture_cache;
        const auto get_id = [](const SceneTexture& t) noexcept { return t.id; };
        const auto get_bytes = [](const SceneTexture& t) noexcept { return t.rgba8.size(); };
        if (cache.lru.size() != textures.size()) RebuildCacheIndex(textures, cache, get_id, get_bytes);

        const auto* src_bytes = reinterpret_cast<const byte*>(texture->rgba8);
        if (const auto it = cache.by_id.find(texture->id); it != cache.by_id.end()) {
            const auto old_idx = static_cast<u32>(it->second);
            SceneTexture& existing = textures[old_idx];
            cache.Touch(old_idx);
            if (existing.width == texture->width && existing.height == texture->height &&
                existing.nearest == texture->nearest && existing.format == texture->format &&
                existing.row_pitch_align == texture->row_pitch_align && existing.rgba8.size() == expected &&
                std::memcmp(existing.rgba8.data(), texture->rgba8, expected) == 0) {
                return true;
            }
            const usize old_size = existing.rgba8.size();
            (void)EvictTexturesFor(textures, cache, expected, old_size, false);
            SceneTexture& dst = textures[cache.by_id.at(texture->id)];
            dst.rgba8.assign(src_bytes, src_bytes + expected);
            cache.bytes_used = (cache.bytes_used - old_size) + expected;
            dst.id = texture->id;
            dst.width = texture->width;
            dst.height = texture->height;
            dst.nearest = texture->nearest;
            dst.format = texture->format;
            dst.row_pitch_align = texture->row_pitch_align;
            ++dst.revision;
            return true;
        }
        std::vector<byte> recycled = EvictTexturesFor(textures, cache, expected, 0u, true);
        recycled.assign(src_bytes, src_bytes + expected);
        const auto new_idx = static_cast<u32>(textures.size());
        SceneTexture& dst = textures.emplace_back();
        dst.id = texture->id;
        dst.width = texture->width;
        dst.height = texture->height;
        dst.nearest = texture->nearest;
        dst.format = texture->format;
        dst.row_pitch_align = texture->row_pitch_align;
        dst.rgba8 = std::move(recycled);
        ++dst.revision;
        cache.by_id.emplace(texture->id, new_idx);
        cache.lru.emplace_back();
        cache.PushFront(new_idx);
        cache.bytes_used += expected;
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetPalette(void* host, u64 palette_id, const u32* rgba8, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || palette_id == 0u || (count > 0 && !rgba8)) return false;
    try {
        auto& palettes = bridge->frame.palettes;
        auto& cache = bridge->palette_cache;
        const auto get_id = [](const auto& p) noexcept { return p.first; };
        const auto get_bytes = [](const auto&) noexcept { return usize{0u}; };
        if (cache.lru.size() != palettes.size()) RebuildCacheIndex(palettes, cache, get_id, get_bytes);
        if (const auto it = cache.by_id.find(palette_id); it != cache.by_id.end()) {
            const auto idx = static_cast<u32>(it->second);
            palettes[idx].second.assign(rgba8, rgba8 + count);
            cache.Touch(idx);
            return true;
        }
        while (!palettes.empty() && cache.max_entries > 0u && palettes.size() >= cache.max_entries) {
            const u32 victim = cache.tail;
            if (victim == CachedResourceIndex::kInvalid) break;
            SwapEraseCacheSlot(palettes, cache, victim, get_id, get_bytes);
        }
        const auto new_idx = static_cast<u32>(palettes.size());
        palettes.emplace_back(palette_id, std::vector<u32>(rgba8, rgba8 + count));
        cache.by_id.emplace(palette_id, new_idx);
        cache.lru.emplace_back();
        cache.PushFront(new_idx);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetCamera(void* host, const contract::CameraView* camera) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !camera || !FiniteVec3(camera->target) || !FiniteVec3(camera->angles) ||
        !FiniteQuat(camera->rotation) || !std::isfinite(camera->distance) || !std::isfinite(camera->focal_length) ||
        !std::isfinite(camera->near_plane) || !std::isfinite(camera->far_plane) || camera->near_plane <= 0.0f ||
        camera->far_plane <= camera->near_plane) {
        return false;
    }
    bridge->frame.camera = {
        ToVec3(camera->target),
        ToVec3(camera->angles),
        Vec4{camera->rotation.x, camera->rotation.y, camera->rotation.z, camera->rotation.w},
        camera->distance,
        camera->focal_length,
        camera->near_plane,
        camera->far_plane,
        camera->cut_epoch,
        camera->allow_widescreen,
        true,
        Vec3{0.0f},
        0.0f,
        Vec2{0.0f},
        0u,
        false,
    };
    return true;
}

bool GameHost::CbSetWorldCamera(void* host, const contract::WorldCamera* camera) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !camera || camera->abi_version != contract::kContractABIVersion ||
        camera->struct_size < sizeof(contract::WorldCamera) || !FiniteVec3(camera->position) ||
        !FiniteQuat(camera->orientation) || !std::isfinite(camera->vfov_rad) || !std::isfinite(camera->near_m) ||
        !std::isfinite(camera->far_m) || !std::isfinite(camera->aspect_override) ||
        !std::isfinite(camera->jitter_ndc.x) || !std::isfinite(camera->jitter_ndc.y) || camera->near_m <= 0.0f ||
        camera->projection_kind > static_cast<u8>(ENGINE_PROJECTION_ORTHOGRAPHIC)) {
        return false;
    }
    const bool is_perspective = camera->projection_kind != static_cast<u8>(ENGINE_PROJECTION_ORTHOGRAPHIC);
    constexpr f32 kMaxV2FovRad = 3.13f;
    if (is_perspective && (camera->vfov_rad <= 0.0f || camera->vfov_rad >= kMaxV2FovRad)) return false;
    if (camera->projection_kind == static_cast<u8>(ENGINE_PROJECTION_PERSPECTIVE_FINITE_REVERSE_Z) &&
        camera->far_m <= camera->near_m) {
        return false;
    }
    const f32 qnorm_sq = camera->orientation.x * camera->orientation.x + camera->orientation.y * camera->orientation.y +
                         camera->orientation.z * camera->orientation.z + camera->orientation.w * camera->orientation.w;
    constexpr f32 kMinQuatNormSq = 1e-6f;
    if (qnorm_sq <= kMinQuatNormSq) return false;
    const f32 inv_q = 1.0f / std::sqrt(qnorm_sq);
    const Vec4 q{camera->orientation.x * inv_q, camera->orientation.y * inv_q, camera->orientation.z * inv_q,
                 camera->orientation.w * inv_q};
    constexpr f32 kDefaultV2Far = 500.0f;
    constexpr f32 kDefaultV2Dist = 12.0f;
    const f32 far_m = camera->far_m > camera->near_m ? camera->far_m : std::max(camera->near_m + 1.0f, kDefaultV2Far);
    const f32 clamped_vfov = std::clamp(camera->vfov_rad > 0.0f ? camera->vfov_rad : 1.0471976f, 0.05f, 3.09f);
    const f32 focal = 1.0f / std::tan(0.5f * clamped_vfov);
    const f32 xx = q.x * q.x;
    const f32 yy = q.y * q.y;
    const f32 xz = q.x * q.z;
    const f32 yz = q.y * q.z;
    const f32 wx = q.w * q.x;
    const f32 wy = q.w * q.y;
    const Vec3 forward{-(2.0f * (xz + wy)), -(2.0f * (yz - wx)), -(1.0f - 2.0f * (xx + yy))};
    const Vec3 eye = ToVec3(camera->position);
    bridge->frame.camera = {
        Vec3{eye.x + forward.x * kDefaultV2Dist, eye.y + forward.y * kDefaultV2Dist,
             eye.z + forward.z * kDefaultV2Dist},
        Vec3{0.0f},
        q,
        kDefaultV2Dist,
        focal,
        camera->near_m,
        far_m,
        camera->cut_epoch,
        (camera->flags & ENGINE_WORLD_CAMERA_FLAG_ALLOW_WIDESCREEN) != 0u,
        true,
        eye,
        camera->aspect_override > 0.0f ? camera->aspect_override : 0.0f,
        Vec2{camera->jitter_ndc.x, camera->jitter_ndc.y},
        camera->projection_kind,
        true,
    };
    return true;
}

contract::MaterialHandle GameHost::CbCreateMaterial(void* host, const contract::MaterialDesc* desc) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !desc || desc->abi_version != contract::kContractABIVersion ||
        desc->struct_size < sizeof(contract::MaterialDesc) || !std::isfinite(desc->roughness) ||
        !std::isfinite(desc->metallic) || !std::isfinite(desc->ior) || !std::isfinite(desc->alpha_cutoff) ||
        !std::isfinite(desc->emissive_factor[0]) || !std::isfinite(desc->emissive_factor[1]) ||
        !std::isfinite(desc->emissive_factor[2])) {
        return 0u;
    }
    try {
        constexpr f32 kDefaultIor = 1.5f;
        const contract::MaterialHandle handle = bridge->next_material_id++;
        bridge->retained_materials.emplace(
            handle,
            SceneMaterial{
                .base_color_tex = desc->base_color_tex,
                .normal_tex = desc->normal_tex,
                .orm_tex = desc->orm_tex,
                .emissive_tex = desc->emissive_tex,
                .roughness = std::clamp(desc->roughness, 0.0f, 1.0f),
                .metallic = std::clamp(desc->metallic, 0.0f, 1.0f),
                .emissive_factor = {desc->emissive_factor[0], desc->emissive_factor[1], desc->emissive_factor[2]},
                .ior = desc->ior > 0.0f ? desc->ior : kDefaultIor,
                .alpha_cutoff = std::clamp(desc->alpha_cutoff, 0.0f, 1.0f),
                .alpha_mode = desc->alpha_mode,
                .blend_mode = desc->blend_mode,
                .flags = desc->flags,
            });
        return handle;
    } catch (...) {
        return 0u;
    }
}

void GameHost::CbDestroyMaterial(void* host, contract::MaterialHandle handle) noexcept {
    try {
        if (auto* bridge = FindActiveBridge(host, false); bridge && handle != 0u)
            bridge->retained_materials.erase(handle);
    } catch (...) {
        return;
    }
}

bool GameHost::CbSetEnvironment(void* host, const contract::SceneEnvironment* env) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !env || !ValidColor(env->clear_color) || !ValidColor(env->ambient_color) ||
        !ValidColor(env->sun_color) || !FiniteVec3(env->sun_direction) || !std::isfinite(env->weather_intensity) ||
        !std::isfinite(env->time_of_day)) {
        return false;
    }
    bridge->frame.clear_color = ToVec4(env->clear_color);
    bridge->frame.environment = {
        ToVec4(env->clear_color),
        ToVec4(env->ambient_color),
        ToVec3(env->sun_direction),
        ToVec4(env->sun_color),
        env->weather_kind,
        std::clamp(env->weather_intensity, 0.0f, 1.0f),
        env->time_of_day,
        env->tonemap,
        env->interior,
        env->widescreen_mode,
        env->hd_lighting,
        env->presentation_phase,
        env->warp_epoch,
    };
    return true;
}

bool GameHost::CbDrawMeshes(void* host, const contract::MeshDraw* meshes, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    return bridge != nullptr && CopyAndTouchDrawList(bridge, meshes, count, bridge->frame.world_meshes);
}

bool GameHost::CbDrawSprites(void* host, const contract::SpriteDraw* sprites, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    return bridge != nullptr && CopyAndTouchDrawList(bridge, sprites, count, bridge->frame.world_sprites);
}

u64 GameHost::CbCreateMesh(void* host, const contract::MeshDraw* mesh) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !mesh) return 0u;
    try {
        SceneMesh copy{};
        if (!copy.Assign(*mesh)) return 0u;
        const u64 handle = bridge->next_retained_mesh_id++;
        bridge->retained_meshes.emplace(handle, std::move(copy));
        return handle;
    } catch (...) {
        return 0u;
    }
}

void GameHost::CbDestroyMesh(void* host, u64 mesh_handle) noexcept {
    auto* bridge = FindActiveBridge(host, false);
    if (!bridge || mesh_handle == 0u) return;
    try {
        if (bridge->retained_meshes.erase(mesh_handle) > 0u && bridge->track_retired_meshes) {
            bridge->retired_mesh_ids.push_back(mesh_handle);
        }
    } catch (...) {
        return;
    }
}

bool GameHost::CbDrawRetainedMeshes(void* host, const contract::RetainedMeshDraw* draws, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || (count > 0u && !draws)) return false;
    try {
        auto& out = bridge->frame.retained_mesh_draws;
        out.resize(count);
        for (usize i = 0; i < count; ++i) {
            const auto& src = draws[i];
            if (src.mesh_handle == 0u || std::ranges::any_of(src.transform, [](f32 v) { return !std::isfinite(v); })) {
                out.clear();
                return false;
            }
            RetainedMeshDrawCmd dst{};
            dst.mesh_handle = src.mesh_handle;
            std::memcpy(dst.transform.data(), src.transform, sizeof(src.transform));
            dst.palette_id = src.palette_id;
            dst.palette_row = src.palette_row;
            dst.layer = src.layer;
            dst.flash = src.flash;
            if (const auto it = bridge->retained_meshes.find(dst.mesh_handle); it != bridge->retained_meshes.end()) {
                TouchTextureAndPalette(*bridge, it->second.texture_id, it->second.brightmap_id,
                                       dst.palette_id != 0u ? dst.palette_id : it->second.palette_id);
            }
            out[i] = dst;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbCaptureBackdrop(void* host, u64 target_texture_id) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || target_texture_id == 0u) return false;
    try {
        bridge->frame.backdrop_captures.push_back(target_texture_id);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSubmitDrawMeta(void* host, const contract::DrawMeta* items, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || (count > 0u && !items) || count > bridge->frame.draw_meta.max_size()) return false;
    for (usize i = 0u; i < count; ++i) {
        const auto& item = items[i];
        if (item.struct_size < sizeof(contract::DrawMeta) ||
            item.render_class > static_cast<u8>(contract::RenderClass::UI) || !std::isfinite(item.support_y)) {
            return false;
        }
    }
    try {
        auto& out = bridge->frame.draw_meta;
        if (count == 0u) {
            out.clear();
        } else {
            out.assign(items, items + count);
        }
        const usize texture_count = bridge->frame.textures.size();
        for (const auto& item : out) {
            TouchCacheId(bridge->texture_cache, texture_count, item.normal_tex_id);
            TouchCacheId(bridge->texture_cache, texture_count, item.orm_tex_id);
            TouchCacheId(bridge->texture_cache, texture_count, item.emissive_tex_id);
        }
        return true;
    } catch (...) {
        return false;
    }
}

namespace internal {

u32 CbSubmitAuras(void* host, const AuraSample* samples, u32 count) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge) return 0u;
    auto& page = bridge->frame.auras;
    page.count = 0u;
    if (count == 0u) return 1u;
    if (!samples || count > page.rows.size()) return 0u;
    for (u32 i = 0u; i < count; ++i) {
        const auto& sample = samples[i];
        if (!ValidAuraSample(sample) || sample.scene_generation != samples[0].scene_generation) return 0u;
        for (u32 j = 0u; j < i; ++j) {
            if (samples[j].owner == sample.owner || samples[j].instance == sample.instance) return 0u;
        }
    }
    std::copy_n(samples, count, page.rows.begin());
    page.count = count;
    return 1u;
}

bool CbSubmitVfxCues(void* host, const VfxCue* cues, u32 count) noexcept {
    return CopyValidatedPodBatch(
        host, cues, count, +[](HostBridge& b) -> std::vector<VfxCue>& { return b.frame.vfx_cues; }, ValidVfxCue);
}

bool CbSubmitLocalLights(void* host, const LocalLight* lights, u32 count) noexcept {
    return CopyValidatedPodBatch(
        host, lights, count, +[](HostBridge& b) -> std::vector<LocalLight>& { return b.frame.local_lights; },
        ValidLocalLight);
}

bool CbSubmitShadowCasters(void* host, const ShadowCaster* casters, u32 count) noexcept {
    return CopyValidatedPodBatch(
        host, casters, count, +[](HostBridge& b) -> std::vector<ShadowCaster>& { return b.frame.shadow_casters; },
        ValidShadowCaster);
}

} // namespace internal

} // namespace sim
