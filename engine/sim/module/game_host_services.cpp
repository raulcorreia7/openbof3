#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace sim {

namespace internal {
[[nodiscard]] HostBridge* ActiveStagingBridge(const GameHost* host) noexcept;
} // namespace internal

namespace {

constexpr usize kMaxTextureBytes = 256u * 1024u * 1024u;
constexpr usize kMaxAudioBankBytes = 64u * 1024u * 1024u;
constexpr usize kMaxPCMFramesPerCall = 192000u;
constexpr f32 kMinSoundPitch = 0.1f;
constexpr f32 kMaxSoundPitch = 8.0f;
constexpr f32 kMinNoticeTtlSec = 0.1f;

[[nodiscard]] bool FiniteVec2(contract::Float2 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

[[nodiscard]] bool FiniteVec3(contract::Float3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool FiniteQuat(contract::Quat4 q) noexcept {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) && std::isfinite(q.w);
}

constexpr f32 kMaxColorComponent = 16.0f;

[[nodiscard]] bool ValidColor(contract::ColorRGBA c) noexcept {
    const auto in_range = [](f32 v) { return std::isfinite(v) && v >= 0.0f && v <= kMaxColorComponent; };
    return in_range(c.r) && in_range(c.g) && in_range(c.b) && in_range(c.a);
}

[[nodiscard]] SceneScissorRect ToScissor(contract::ScissorRect s) noexcept {
    return {s.x, s.y, s.w, s.h, s.enabled};
}

[[nodiscard]] BlendMode ClampBlend(u8 raw) noexcept {
    if (raw <= static_cast<u8>(BlendMode::QuarterAdditive)) return static_cast<BlendMode>(raw);
    return BlendMode::Alpha;
}

[[nodiscard]] Vec4 ToVec4(contract::ColorRGBA c) noexcept {
    return {c.r, c.g, c.b, c.a};
}

[[nodiscard]] Vec3 ToVec3(contract::Float3 v) noexcept {
    return {v.x, v.y, v.z};
}

[[nodiscard]] Vec2 ToVec2(contract::Float2 v) noexcept {
    return {v.x, v.y};
}

[[nodiscard]] HostBridge* FindActiveBridge(void* host, bool require_active = true) noexcept {
    if (!host) return nullptr;
    auto& self = *static_cast<GameHost*>(host);
    if (auto* staged = internal::ActiveStagingBridge(&self)) return staged;
    if (require_active && !self.IsLoaded()) return nullptr;
    return &self.Runtime().Bridge();
}

[[nodiscard]] HostBridge* FindProviderBridge(void* host) noexcept {
    if (!host) return nullptr;
    return &static_cast<GameHost*>(host)->Runtime().Bridge();
}

[[nodiscard]] bool ComputeTextureUploadBytes(const contract::TextureUpload& texture, usize& out_expected) noexcept {
    constexpr u64 kRgbaBytesPerPixel = 4u;
    u64 bpp = 0u;
    if (texture.format == contract::kTextureFormatR8Indexed) {
        bpp = 1u;
    } else if (texture.format == contract::kTextureFormatRGBA8) {
        bpp = kRgbaBytesPerPixel;
    }
    if (bpp == 0u) return false;
    const u64 max_bytes = static_cast<u64>(std::min<u64>(kMaxTextureBytes, std::numeric_limits<usize>::max()));
    u64 row_bytes = static_cast<u64>(texture.width) * bpp;
    if (texture.row_pitch_align > 1u) {
        const u64 align = static_cast<u64>(texture.row_pitch_align);
        if (row_bytes > std::numeric_limits<u64>::max() - (align - 1u)) return false;
        const u64 blocks = (row_bytes + align - 1u) / align;
        if (blocks > max_bytes / align) return false;
        row_bytes = blocks * align;
    }
    if (row_bytes == 0u || row_bytes > max_bytes) return false;
    const u64 height = static_cast<u64>(texture.height);
    if (height > max_bytes / row_bytes) return false;
    out_expected = static_cast<usize>(row_bytes * height);
    return true;
}

[[nodiscard]] bool CopyMesh(const contract::MeshDraw& src, SceneMesh& dst) {
    if (src.vertex_count > 0 && !src.vertices) return false;
    if (src.index_count > 0 && !src.indices) return false;
    dst.vertices.resize(src.vertex_count);
    for (usize i = 0; i < src.vertex_count; ++i) {
        const auto& v = src.vertices[i];
        if (!FiniteVec3(v.position) || !FiniteVec2(v.uv) || !FiniteVec3(v.normal) || !ValidColor(v.color)) {
            return false;
        }
        dst.vertices[i] = {ToVec3(v.position), ToVec2(v.uv), ToVec4(v.color), ToVec3(v.normal)};
    }
    dst.indices.assign(src.indices, src.indices + src.index_count);
    dst.texture_id = src.texture_id;
    dst.brightmap_id = src.brightmap_id;
    dst.layer = src.layer;
    dst.blend = ClampBlend(src.blend);
    dst.depth_test = src.depth_test;
    dst.depth_write = src.depth_write;
    dst.cutout = src.cutout;
    dst.flash = src.flash;
    dst.palette_id = src.palette_id;
    dst.palette_row = src.palette_row;
    dst.abr_mode = src.abr_mode;
    dst.semi_transparent = src.semi_transparent;
    dst.scissor = ToScissor(src.scissor);
    return true;
}

[[nodiscard]] bool CopySprite(const contract::SpriteDraw& src, SceneSprite& dst) noexcept {
    if (!FiniteVec3(src.position) || !FiniteVec2(src.size) || !FiniteVec2(src.pivot) || !FiniteVec2(src.uv_min) ||
        !FiniteVec2(src.uv_max) || !ValidColor(src.color)) {
        return false;
    }
    if (src.size.x < 0.0f || src.size.y < 0.0f) return false;
    dst.position = ToVec3(src.position);
    dst.size = ToVec2(src.size);
    dst.pivot = ToVec2(src.pivot);
    dst.uv_min = ToVec2(src.uv_min);
    dst.uv_max = ToVec2(src.uv_max);
    dst.color = ToVec4(src.color);
    dst.texture_id = src.texture_id;
    dst.brightmap_id = src.brightmap_id;
    dst.layer = src.layer;
    dst.blend = ClampBlend(src.blend);
    dst.world_space = src.world_space;
    dst.mirror = src.mirror;
    dst.depth_test = src.depth_test;
    dst.depth_write = src.depth_write;
    dst.flash = src.flash;
    dst.palette_id = src.palette_id;
    dst.palette_row = src.palette_row;
    dst.abr_mode = src.abr_mode;
    dst.semi_transparent = src.semi_transparent;
    dst.scissor = ToScissor(src.scissor);
    return true;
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
    if (const auto it = cache.by_id.find(id); it != cache.by_id.end()) {
        cache.Touch(static_cast<u32>(it->second));
    }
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
        const bool over_entries = allow_insert && textures.size() >= cache.max_entries;
        const bool over_bytes =
            cache.max_bytes > 0u && (cache.bytes_used - reserved_old_bytes) + needed_bytes > cache.max_bytes;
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

void EvictPalettesForInsert(std::vector<std::pair<u64, std::vector<u32>>>& palettes, CachedResourceIndex& cache) {
    const auto get_id = [](const auto& p) noexcept { return p.first; };
    const auto get_bytes = [](const auto&) noexcept { return usize{0u}; };
    while (!palettes.empty() && palettes.size() >= cache.max_entries) {
        const u32 victim = cache.tail;
        if (victim == CachedResourceIndex::kInvalid) break;
        SwapEraseCacheSlot(palettes, cache, victim, get_id, get_bytes);
    }
}

} // namespace

bool GameHost::CbUploadTexture(void* host, const contract::TextureUpload* texture) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !texture || texture->id == 0u || texture->width == 0u || texture->height == 0u) return false;
    usize expected = 0u;
    if (!ComputeTextureUploadBytes(*texture, expected) || !texture->rgba8 || texture->byte_count != expected) {
        return false;
    }
    try {
        auto& textures = bridge->frame.textures;
        auto& cache = bridge->texture_cache;
        const auto get_id = [](const SceneTexture& t) noexcept { return t.id; };
        const auto get_bytes = [](const SceneTexture& t) noexcept { return t.rgba8.size(); };
        if (cache.lru.size() != textures.size()) {
            RebuildCacheIndex(textures, cache, get_id, get_bytes);
        }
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
            const usize idx = cache.by_id.at(texture->id);
            SceneTexture& dst = textures[idx];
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
        if (cache.lru.size() != palettes.size()) {
            RebuildCacheIndex(palettes, cache, get_id, get_bytes);
        }
        if (const auto it = cache.by_id.find(palette_id); it != cache.by_id.end()) {
            const auto idx = static_cast<u32>(it->second);
            palettes[idx].second.assign(rgba8, rgba8 + count);
            cache.Touch(idx);
            return true;
        }
        EvictPalettesForInsert(palettes, cache);
        const auto new_idx = static_cast<u32>(palettes.size());
        auto& entry = palettes.emplace_back(palette_id, std::vector<u32>{});
        entry.second.assign(rgba8, rgba8 + count);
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
    };
    return true;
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
    };
    return true;
}

namespace {

template <class Src, class Dst, class CopyFn>
bool CopyAndTouchDrawList(HostBridge* bridge, const Src* items, usize count, std::vector<Dst>& out,
                          CopyFn&& copy_fn) noexcept {
    if (!bridge || (count > 0u && !items)) return false;
    try {
        out.resize(count);
        for (usize i = 0u; i < count; ++i) {
            if (!copy_fn(items[i], out[i])) {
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

bool GameHost::CbDrawMeshes(void* host, const contract::MeshDraw* meshes, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    return bridge != nullptr &&
           CopyAndTouchDrawList(bridge, meshes, count, bridge->frame.world_meshes,
                                [](const contract::MeshDraw& src, SceneMesh& dst) { return CopyMesh(src, dst); });
}

bool GameHost::CbDrawSprites(void* host, const contract::SpriteDraw* sprites, usize count) noexcept {
    auto* bridge = FindActiveBridge(host);
    return bridge != nullptr &&
           CopyAndTouchDrawList(bridge, sprites, count, bridge->frame.world_sprites,
                                [](const contract::SpriteDraw& src, SceneSprite& dst) { return CopySprite(src, dst); });
}

u64 GameHost::CbCreateMesh(void* host, const contract::MeshDraw* mesh) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !mesh) return 0u;
    try {
        SceneMesh copy{};
        if (!CopyMesh(*mesh, copy)) return 0u;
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
            if (src.mesh_handle == 0u) {
                out.clear();
                return false;
            }
            for (const f32 v : src.transform) {
                if (!std::isfinite(v)) {
                    out.clear();
                    return false;
                }
            }
            RetainedMeshDrawCmd dst{};
            dst.mesh_handle = src.mesh_handle;
            std::memcpy(dst.transform.data(), src.transform, sizeof(src.transform));
            dst.palette_id = src.palette_id;
            dst.palette_row = src.palette_row;
            dst.layer = src.layer;
            dst.flash = src.flash;
            if (const auto it = bridge->retained_meshes.find(dst.mesh_handle); it != bridge->retained_meshes.end()) {
                const u64 pal_id = dst.palette_id != 0u ? dst.palette_id : it->second.palette_id;
                TouchTextureAndPalette(*bridge, it->second.texture_id, it->second.brightmap_id, pal_id);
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

bool GameHost::CbLoadBank(void* host, u64 bank_id, const u8* data, usize size) noexcept {
    auto* bridge = FindActiveBridge(host, false);
    if (!bridge || bank_id == 0u || !data || size == 0u || size > kMaxAudioBankBytes) return false;
    try {
        AudioBankUpload bank{};
        bank.bank_id = bank_id;
        bank.bytes.resize(size);
        std::memcpy(bank.bytes.data(), data, size);
        bridge->frame.audio_banks.push_back(std::move(bank));
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbPlayMusic(void* host, u64 track_id, f32 gain, bool loop) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(gain)) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::PlayMusic;
        cmd.id = track_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
        cmd.loop = loop;
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbStopMusic(void* host, u32 fade_ms) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::StopMusic;
        cmd.param = fade_ms;
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbPlaySound(void* host, const contract::SoundCue* sound) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !sound || !std::isfinite(sound->gain) || !std::isfinite(sound->pitch) ||
        !std::isfinite(sound->pan) || !FiniteVec3(sound->position)) {
        return false;
    }
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::PlaySound;
        cmd.id = sound->sound_id;
        cmd.gain = std::clamp(sound->gain, 0.0f, 2.0f);
        cmd.pitch = std::clamp(sound->pitch, kMinSoundPitch, kMaxSoundPitch);
        cmd.pan = std::clamp(sound->pan, -1.0f, 1.0f);
        cmd.position = ToVec3(sound->position);
        cmd.spatial = sound->spatial;
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbPlayVoice(void* host, u64 stream_id, f32 gain) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(gain)) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::PlayVoice;
        cmd.id = stream_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetReverb(void* host, u8 mode, u32 preset) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::SetReverb;
        cmd.mode = mode;
        cmd.param = preset;
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetVolume(void* host, f32 master, f32 music, f32 sfx, bool mono) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(master) || !std::isfinite(music) || !std::isfinite(sfx)) return false;
    bridge->frame.audio_mix.master = std::clamp(master, 0.0f, 2.0f);
    bridge->frame.audio_mix.music = std::clamp(music, 0.0f, 2.0f);
    bridge->frame.audio_mix.sfx = std::clamp(sfx, 0.0f, 2.0f);
    bridge->frame.audio_mix.mono = mono;
    return true;
}

bool GameHost::CbSubmitPCM(void* host, const i16* stereo, usize frame_count, u32 sample_rate) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || sample_rate == 0u || frame_count > kMaxPCMFramesPerCall || (frame_count > 0u && !stereo)) {
        return false;
    }
    try {
        const usize sample_count = frame_count * 2u;
        const usize start = bridge->frame.pcm_buffer.size();
        bridge->frame.pcm_buffer.resize(start + sample_count);
        if (sample_count > 0u) {
            std::memcpy(bridge->frame.pcm_buffer.data() + start, stereo, sample_count * sizeof(i16));
        }
        bridge->frame.pcm_sample_rate = sample_rate;
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetVoiceParams(void* host, u64 voice_id, f32 gain, f32 pitch, f32 pan,
                                const contract::Float3* position, bool spatial) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || voice_id == 0u || !std::isfinite(gain) || !std::isfinite(pitch) || !std::isfinite(pan)) {
        return false;
    }
    if (position && !FiniteVec3(*position)) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = AudioCommand::Kind::SetVoiceParams;
        cmd.id = voice_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
        cmd.pitch = std::clamp(pitch, kMinSoundPitch, kMaxSoundPitch);
        cmd.pan = std::clamp(pan, -1.0f, 1.0f);
        cmd.position = position ? ToVec3(*position) : Vec3{0.0f};
        cmd.spatial = spatial;
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbAttachSynth(void* host, cstr name, contract::AudioSynthFn fn, void* user_data) noexcept {
    auto* bridge = FindActiveBridge(host, false);
    if (!bridge || !name || name[0] == '\0' || !fn) return false;
    try {
        bridge->frame.audio_synths.push_back({Str{name}, fn, user_data});
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbStatFile(void* host, cstr path, contract::FileStat* out) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out || !bridge->vfs_provider.stat_file) return false;
    *out = {};
    return bridge->vfs_provider.stat_file(bridge->vfs_provider.context, path, &out->size, &out->is_directory,
                                          &out->exists);
}

bool GameHost::CbReadFile(void* host, cstr path, u8* out, usize capacity, usize* out_size) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !out_size || (capacity > 0 && !out) || !bridge->vfs_provider.read_file) return false;
    *out_size = 0u;
    return bridge->vfs_provider.read_file(bridge->vfs_provider.context, path, out, capacity, out_size);
}

bool GameHost::CbPrefetchFile(void* host, cstr path) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path || !bridge->vfs_provider.prefetch_file) return false;
    return bridge->vfs_provider.prefetch_file(bridge->vfs_provider.context, path);
}

bool GameHost::CbGetContent(void* host, u64* out_schema, const void** out_data) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !out_schema || !out_data) return false;
    *out_schema = bridge->content.schema;
    *out_data = bridge->content.data.get();
    return bridge->content.data != nullptr;
}

bool GameHost::CbShowScreen(void* host, cstr screen_id) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !screen_id || screen_id[0] == '\0') return false;
    try {
        bridge->frame.ui_commands.show_screens.emplace_back(screen_id);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbHideScreen(void* host, cstr screen_id) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !screen_id || screen_id[0] == '\0') return false;
    try {
        bridge->frame.ui_commands.hide_screens.emplace_back(screen_id);
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetUIValue(void* host, cstr key, const contract::UIValue* value) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !key || !value) return false;
    try {
        UIBindingUpdate upd{};
        upd.key.assign(key);
        switch (value->kind) {
        case contract::kUIBool:
            upd.kind = UIBindingUpdate::Kind::Bool;
            upd.flag = value->flag;
            break;
        case contract::kUIInt:
            upd.kind = UIBindingUpdate::Kind::Int;
            upd.integer = value->integer;
            break;
        case contract::kUIFloat:
            if (!std::isfinite(value->number)) return false;
            upd.kind = UIBindingUpdate::Kind::Float;
            upd.number = value->number;
            break;
        case contract::kUIText:
            upd.kind = UIBindingUpdate::Kind::Text;
            upd.text.assign(value->text ? value->text : "");
            break;
        default:
            return false;
        }
        bridge->frame.ui_commands.bindings.push_back(std::move(upd));
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbNotify(void* host, u8 severity, cstr title, cstr body, f32 ttl_sec) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(ttl_sec)) return false;
    try {
        bridge->frame.ui_commands.notifications.push_back(
            {severity, Str{title ? title : ""}, Str{body ? body : ""}, std::max(kMinNoticeTtlSec, ttl_sec)});
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbRumble(void* host, const contract::RumblePulse* pulse) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !pulse || !std::isfinite(pulse->low_frequency) || !std::isfinite(pulse->high_frequency)) {
        return false;
    }
    bridge->frame.rumble = {
        std::clamp(pulse->low_frequency, 0.0f, 1.0f),
        std::clamp(pulse->high_frequency, 0.0f, 1.0f),
        pulse->duration_ms,
    };
    return true;
}

u64 GameHost::CbVideoOpen(void* host, contract::StrView path) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || !path.utf8 || path.size == 0u || !bridge->video_provider.open) return 0u;
    return bridge->video_provider.open(bridge->video_provider.context, path);
}

bool GameHost::CbVideoReadFrame(void* host, u64 stream_handle, contract::VideoFrame* out_frame) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || stream_handle == 0u || !out_frame || !bridge->video_provider.read_frame) return false;
    *out_frame = {};
    return bridge->video_provider.read_frame(bridge->video_provider.context, stream_handle, out_frame);
}

void GameHost::CbVideoClose(void* host, u64 stream_handle) noexcept {
    auto* bridge = FindProviderBridge(host);
    if (!bridge || stream_handle == 0u || !bridge->video_provider.close) return;
    bridge->video_provider.close(bridge->video_provider.context, stream_handle);
}

} // namespace sim
