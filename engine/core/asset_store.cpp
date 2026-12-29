#include <engine/core/asset_store.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>

#include "format/codecs.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <type_traits>
#include <utility>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
  #pragma GCC diagnostic ignored "-Wunused-function"
  #pragma GCC diagnostic ignored "-Wunused-parameter"
  #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

// NOLINTBEGIN
#ifndef __clang_analyzer__
  #define CGLTF_IMPLEMENTATION
#endif
#include <cgltf.h>
// NOLINTEND

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

namespace core {

namespace {

[[nodiscard]] Str NormalizeMatchPath(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const char norm = (ch == '\\') ? '/' : ch;
        if (norm == '/' && !out.empty() && out.back() == '/') continue;
        out.push_back(norm);
    }
    while (!out.empty() && out.front() == '/') out.erase(out.begin());
    while (!out.empty() && out.back() == '/') out.pop_back();
    return out;
}

[[nodiscard]] bool PathsMatchExactOrSuffix(StrView entry_path, StrView query_path) {
    if (entry_path.empty() || query_path.empty()) return false;
    if (entry_path == query_path) return true;
    if (entry_path.size() > query_path.size() && entry_path.ends_with(query_path) &&
        entry_path[entry_path.size() - query_path.size() - 1u] == '/') {
        return true;
    }
    if (query_path.size() > entry_path.size() && query_path.ends_with(entry_path) &&
        query_path[query_path.size() - entry_path.size() - 1u] == '/') {
        return true;
    }
    return false;
}

[[nodiscard]] constexpr u32 NextGeneration(u32 gen) noexcept {
    return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
}

} // namespace

struct AssetSystem::Impl {
    struct Entry {
        u32 generation = 1;
        bool occupied = false;
        StrID asset_id{};
        Str vfs_path;
        StrID format{};
        u32 ref_count = 0;
        u64 load_epoch = 0;
        AssetState state = AssetState::Pending;
        AssetError error = AssetError::None;
        std::shared_ptr<const AssetPayload> payload;
    };

    explicit Impl(io::AsyncVFS& vfs_in) : vfs(vfs_in) {}

    void DispatchLoadLocked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrID format) {
        ++in_flight;
        dispatch_count.fetch_add(1, std::memory_order_relaxed);

        vfs.ReadAsync(vfs_path, [this, slot_index, generation, epoch, format](io::AsyncVFS::ReadResult result) {
            ENGINE_PROFILE_ZONE_NAMED("asset_store_load");
            AssetState final_state = AssetState::Failed;
            AssetError final_error = AssetError::None;
            std::shared_ptr<const AssetPayload> final_payload;

            if (!result) {
                final_error = AssetError::VFSError;
            } else {
                auto decoded = adapters.Decode(format, ByteSpan{result->data(), result->size()});
                if (!decoded) {
                    final_error = decoded.error();
                } else {
                    final_state = AssetState::Ready;
                    final_payload = std::make_shared<AssetPayload>(std::move(*decoded));
                }
            }

            {
                std::scoped_lock lock(mtx);
                if (slot_index < slots.size()) {
                    Entry& e = slots[slot_index];
                    if (e.occupied && e.generation == generation && e.load_epoch == epoch) {
                        e.state = final_state;
                        e.error = final_error;
                        e.payload = std::move(final_payload);
                    }
                }
                --in_flight;
                cv.notify_all();
            }
        });
    }

    void InvalidateSlotLocked(u32 slot_index) {
        Entry& e = slots[slot_index];
        e.state = AssetState::Pending;
        e.error = AssetError::None;
        e.payload.reset();
        ++e.load_epoch;
        invalidation_count.fetch_add(1u, std::memory_order_relaxed);
        DispatchLoadLocked(slot_index, e.generation, e.load_epoch, e.vfs_path, e.format);
    }

    io::AsyncVFS& vfs;
    FormatRegistry adapters;

    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    std::vector<Entry> slots;
    std::vector<u32> free_list;
    ankerl::unordered_dense::map<StrID, u32> by_id;
    u64 in_flight = 0;
    std::atomic<u64> dispatch_count{0};
    std::atomic<u64> invalidation_count{0};
};

AssetSystem::AssetSystem(io::AsyncVFS& vfs) : m_impl(MakeHeapBox<Impl>(vfs)) {}

AssetSystem::~AssetSystem() {
    std::unique_lock lock(m_impl->mtx);
    m_impl->cv.wait(lock, [this] { return m_impl->in_flight == 0; });
}

void AssetSystem::RegisterAdapter(StrID format, FormatDecodeFn fn) {
    m_impl->adapters.RegisterAdapter(format, std::move(fn));
}

AssetHandle AssetSystem::Request(StrID asset_id, StrView vfs_path, StrID format) {
    std::scoped_lock lock(m_impl->mtx);

    if (const auto it = m_impl->by_id.find(asset_id); it != m_impl->by_id.end()) {
        const u32 idx = it->second;
        Impl::Entry& existing = m_impl->slots[idx];
        ++existing.ref_count;
        if (existing.state == AssetState::Failed) {
            existing.vfs_path = Str(vfs_path);
            existing.format = format;
            existing.state = AssetState::Pending;
            existing.error = AssetError::None;
            existing.payload.reset();
            ++existing.load_epoch;
            m_impl->DispatchLoadLocked(idx, existing.generation, existing.load_epoch, existing.vfs_path,
                                       existing.format);
        }
        return AssetHandle{idx, existing.generation};
    }

    u32 idx = 0;
    if (!m_impl->free_list.empty()) {
        idx = m_impl->free_list.back();
        m_impl->free_list.pop_back();
    } else {
        idx = static_cast<u32>(m_impl->slots.size());
        m_impl->slots.emplace_back();
    }

    Impl::Entry& entry = m_impl->slots[idx];
    entry.occupied = true;
    entry.asset_id = asset_id;
    entry.vfs_path = Str(vfs_path);
    entry.format = format;
    entry.ref_count = 1;
    ++entry.load_epoch;
    entry.state = AssetState::Pending;
    entry.error = AssetError::None;
    entry.payload.reset();

    m_impl->by_id.emplace(asset_id, idx);
    m_impl->DispatchLoadLocked(idx, entry.generation, entry.load_epoch, entry.vfs_path, entry.format);
    return AssetHandle{idx, entry.generation};
}

AssetState AssetSystem::State(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return AssetState::Failed;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetState::Failed;
    return e.state;
}

AssetError AssetSystem::error(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return AssetError::InvalidHandle;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetError::InvalidHandle;
    return e.error;
}

std::shared_ptr<const AssetPayload> AssetSystem::get(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return nullptr;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.state != AssetState::Ready) return nullptr;
    return e.payload;
}

bool AssetSystem::Wait(AssetHandle handle) const {
    std::unique_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return false;
    m_impl->cv.wait(lock, [this, handle] {
        const Impl::Entry& e = m_impl->slots[handle.index];
        return !e.occupied || e.generation != handle.generation || e.state != AssetState::Pending;
    });
    const Impl::Entry& e = m_impl->slots[handle.index];
    return e.occupied && e.generation == handle.generation && e.state == AssetState::Ready;
}

void AssetSystem::Release(AssetHandle handle) {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return;
    Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.ref_count == 0) return;

    --e.ref_count;
    if (e.ref_count == 0) {
        m_impl->by_id.erase(e.asset_id);
        e.occupied = false;
        e.asset_id = StrID{};
        e.vfs_path.clear();
        e.format = StrID{};
        e.payload.reset();
        e.generation = NextGeneration(e.generation);
        m_impl->free_list.push_back(handle.index);
    }
}

bool AssetSystem::Invalidate(StrID asset_id) {
    std::scoped_lock lock(m_impl->mtx);
    const auto it = m_impl->by_id.find(asset_id);
    if (it == m_impl->by_id.end()) return false;

    const u32 idx = it->second;
    if (!m_impl->slots[idx].occupied) return false;
    m_impl->InvalidateSlotLocked(idx);
    return true;
}

usize AssetSystem::InvalidatePath(StrView vfs_path) {
    const Str query = NormalizeMatchPath(vfs_path);
    if (query.empty()) return 0u;

    std::scoped_lock lock(m_impl->mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_impl->slots.size()); ++idx) {
        const Impl::Entry& e = m_impl->slots[idx];
        if (!e.occupied) continue;
        if (PathsMatchExactOrSuffix(NormalizeMatchPath(e.vfs_path), query)) {
            m_impl->InvalidateSlotLocked(idx);
            ++reloaded;
        }
    }
    return reloaded;
}

usize AssetSystem::InvalidateAll() {
    std::scoped_lock lock(m_impl->mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_impl->slots.size()); ++idx) {
        if (!m_impl->slots[idx].occupied) continue;
        m_impl->InvalidateSlotLocked(idx);
        ++reloaded;
    }
    return reloaded;
}

usize AssetSystem::ResidentCount() const {
    std::scoped_lock lock(m_impl->mtx);
    return m_impl->by_id.size();
}

u64 AssetSystem::DispatchCount() const noexcept {
    return m_impl->dispatch_count.load(std::memory_order_relaxed);
}

u64 AssetSystem::InvalidationCount() const noexcept {
    return m_impl->invalidation_count.load(std::memory_order_relaxed);
}

namespace {

constexpr usize kMaxTextureAssetBytes = usize{64} * kBytesPerMiB;
constexpr usize kMaxSpriteAssetBytes = usize{64} * kBytesPerMiB;
constexpr usize kMaxModelAssetBytes = usize{64} * kBytesPerMiB;
constexpr usize kMaxMaterialAssetBytes = usize{1} * kBytesPerMiB;
constexpr usize kMaxShaderAssetBytes = usize{1} * kBytesPerMiB;
constexpr usize kMaxAudioAssetBytes = usize{32} * kBytesPerMiB;
constexpr usize kMaxFontAssetBytes = usize{16} * kBytesPerMiB;
constexpr usize kMaxMovieAssetBytes = usize{256} * kBytesPerMiB;
constexpr usize kMaxLocaleAssetBytes = usize{4} * kBytesPerMiB;
constexpr usize kMaxOverlayAssetBytes = usize{4} * kBytesPerMiB;
constexpr usize kMaxDataAssetBytes = usize{16} * kBytesPerMiB;
constexpr usize kMaxSpriteMetaBytes = usize{1} * kBytesPerMiB;
constexpr u32 kMsdfChannelCount = 3u;
constexpr u32 kMtsdfChannelCount = 4u;
constexpr f32 kDefaultPivot = 0.5f;
constexpr usize kTriangleVertices = 3u;
constexpr usize kVec2Components = 2u;
constexpr usize kVec3Components = 3u;
constexpr usize kVec4Components = 4u;
constexpr usize kAlphaComponentIndex = 3u;
constexpr usize kMaxGlbFileBytes = kMaxModelAssetBytes;
constexpr u8 kAsciiMinPrintable = 0x20u;
constexpr u8 kAsciiDel = 0x7Fu;

constexpr std::array<StrView, 3u> kTextureExts{".ktx2", ".png", ".webp"};
constexpr std::array<StrView, 3u> kSpriteExts{".ktx2", ".png", ".webp"};
constexpr std::array<StrView, 2u> kModelExts{".glb", ".gltf"};
constexpr std::array<StrView, 1u> kMaterialExts{".mat.toml"};
constexpr std::array<StrView, 6u> kShaderExts{".slang", ".glsl", ".vert", ".frag", ".comp", ".toml"};
constexpr std::array<StrView, 4u> kAudioExts{".opus", ".flac", ".ogg", ".wav"};
constexpr std::array<StrView, 6u> kFontExts{".ttf", ".otf", ".ttc", ".ktx2", ".png", ".toml"};
constexpr std::array<StrView, 1u> kMovieExts{".webm"};
constexpr std::array<StrView, 1u> kLocaleExts{".toml"};
constexpr std::array<StrView, 3u> kOverlayExts{".rml", ".rcss", ".toml"};
constexpr std::array<StrView, 3u> kDataExts{".toml", ".json", ".csv"};

constexpr std::array<SemanticNamespaceSpec, kSemanticNamespaceCount> kSemanticSpecs{{
    {SemanticNamespace::Textures, "textures", "assets/textures/", kTextureExts, kMaxTextureAssetBytes},
    {SemanticNamespace::Sprites, "sprites", "assets/sprites/", kSpriteExts, kMaxSpriteAssetBytes},
    {SemanticNamespace::Models, "models", "assets/models/", kModelExts, kMaxModelAssetBytes},
    {SemanticNamespace::Materials, "materials", "assets/materials/", kMaterialExts, kMaxMaterialAssetBytes},
    {SemanticNamespace::Shaders, "shaders", "assets/shaders/", kShaderExts, kMaxShaderAssetBytes},
    {SemanticNamespace::Audio, "audio", "assets/audio/", kAudioExts, kMaxAudioAssetBytes},
    {SemanticNamespace::Fonts, "fonts", "assets/fonts/", kFontExts, kMaxFontAssetBytes},
    {SemanticNamespace::Movies, "movies", "assets/movies/", kMovieExts, kMaxMovieAssetBytes},
    {SemanticNamespace::Locales, "locales", "assets/locales/", kLocaleExts, kMaxLocaleAssetBytes},
    {SemanticNamespace::Overlays, "overlays", "assets/overlays/", kOverlayExts, kMaxOverlayAssetBytes},
    {SemanticNamespace::Data, "data", "assets/data/", kDataExts, kMaxDataAssetBytes},
}};

[[nodiscard]] bool EndsWithIgnoreCaseAscii(StrView value, StrView suffix) noexcept {
    if (value.size() < suffix.size()) return false;
    return EqualsIgnoreCaseAscii(value.substr(value.size() - suffix.size()), suffix);
}

[[nodiscard]] bool StartsWithIgnoreCaseAscii(StrView value, StrView prefix) noexcept {
    if (value.size() < prefix.size()) return false;
    return EqualsIgnoreCaseAscii(value.substr(0u, prefix.size()), prefix);
}

[[nodiscard]] Expected<std::vector<byte>, SemanticError> ReadBoundedFromMount(const io::Mount& mount,
                                                                              StrView canonical_path, usize max_bytes) {
    auto opened = mount.Open(canonical_path);
    if (!opened) {
        return std::unexpected(opened.error() == io::VfsError::NotFound ? SemanticError::NotFound
                                                                        : SemanticError::IoFailed);
    }
    const u64 file_size = (*opened)->size();
    if (max_bytes > 0u && file_size > static_cast<u64>(max_bytes)) {
        return std::unexpected(SemanticError::BudgetExceeded);
    }
    if (file_size > static_cast<u64>(std::numeric_limits<usize>::max())) {
        return std::unexpected(SemanticError::BudgetExceeded);
    }
    std::vector<byte> out(static_cast<usize>(file_size));
    if (!out.empty() && !io::ReadExact(**opened, 0u, MutByteSpan{out})) {
        return std::unexpected(SemanticError::IoFailed);
    }
    return out;
}

template <typename MountSpan, typename GetPriority, typename GetProvider, typename MakeResult>
auto ResolveMountFirst(const MountSpan& mounts, Span<const SemanticCandidate> candidates, GetPriority&& get_priority,
                       GetProvider&& get_provider, MakeResult&& make_result)
    -> Expected<std::invoke_result_t<MakeResult, const typename MountSpan::value_type&, const SemanticCandidate&, u64>,
                SemanticError> {
    using ResultT =
        std::invoke_result_t<MakeResult, const typename MountSpan::value_type&, const SemanticCandidate&, u64>;
    for (usize level_begin = 0u; level_begin < mounts.size();) {
        const auto level_prio = get_priority(mounts[level_begin]);
        usize level_end = level_begin + 1u;
        while (level_end < mounts.size() && get_priority(mounts[level_end]) == level_prio) ++level_end;

        Opt<ResultT> winner;
        for (usize i = level_begin; i < level_end; ++i) {
            const auto& entry = mounts[i];
            const auto& provider = get_provider(entry);
            if (!provider) continue;
            for (const auto& cand : candidates) {
                const auto st = provider->Stat(cand.path);
                if (!st) {
                    if (st.error() != io::VfsError::NotFound) return std::unexpected(SemanticError::IoFailed);
                    continue;
                }
                if (st->directory) continue;
                if (winner.has_value()) return std::unexpected(SemanticError::Ambiguous);
                winner = make_result(entry, cand, st->size);
                break; // First supported format match in this winning mount wins.
            }
        }
        if (winner.has_value()) return std::move(*winner);
        level_begin = level_end;
    }
    return std::unexpected(SemanticError::NotFound);
}

[[nodiscard]] u64 FindMountGeneration(const auto& mounts, io::Vfs::mount_id id) noexcept {
    for (const auto& e : mounts) {
        if (e.id == id) return e.generation;
    }
    return 0u;
}

[[nodiscard]] Expected<DecodedTextureAsset, SemanticError> DecodeTextureBytes(ByteSpan bytes, StrView path,
                                                                              StrView pack_id, StrView extension) {
    DecodedTextureAsset out{};
    out.path = Str(path);
    out.pack_id = Str(pack_id);
    if (EqualsIgnoreCaseAscii(extension, ".ktx2") || EndsWithIgnoreCaseAscii(path, ".ktx2")) {
        auto ktx = detail::DecodeKtx2(bytes);
        if (!ktx || !ktx->custom) return std::unexpected(SemanticError::ParseFailed);
        const auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(ktx->custom);
        out.width = hdr->pixel_width;
        out.height = hdr->pixel_height;
        out.channels = kRgbaChannels;
        out.mip_count = std::max(1u, hdr->level_count);
        out.vk_format = hdr->vk_format;
        out.from_ktx2 = true;
        out.rgba8 = hdr->rgba8_level0;
        return out;
    }

    auto img = DecodeImage(bytes);
    if (!img) return std::unexpected(SemanticError::ParseFailed);
    out.width = img->width;
    out.height = img->height;
    out.channels = img->channels;
    out.mip_count = 1u;
    out.from_ktx2 = false;
    out.rgba8 = std::move(img->rgba8);
    return out;
}

[[nodiscard]] Str StripExtensionStem(StrView path, StrView ext) {
    if (!ext.empty() && EndsWithIgnoreCaseAscii(path, ext)) {
        return Str(path.substr(0u, path.size() - ext.size()));
    }
    const usize dot = path.rfind('.');
    const usize slash = path.rfind('/');
    if (dot != StrView::npos && (slash == StrView::npos || dot > slash)) {
        return Str(path.substr(0u, dot));
    }
    return Str(path);
}

[[nodiscard]] Opt<f32> ReadFiniteFloat(const toml::Table& tbl, StrView key) noexcept {
    if (const auto f = tbl.GetF64(key); f && std::isfinite(*f)) {
        return static_cast<f32>(*f);
    }
    if (const auto i = tbl.GetI64(key)) {
        return static_cast<f32>(*i);
    }
    return std::nullopt;
}

[[nodiscard]] bool ReadSpritePivotAxis(const toml::Table& tbl, StrView px_key, StrView norm_key, u32 axis_extent,
                                       f32& out_pivot) noexcept {
    if (const auto px = ReadFiniteFloat(tbl, px_key)) {
        out_pivot = *px / static_cast<f32>(axis_extent);
    } else if (tbl.find(norm_key) != nullptr) {
        const auto norm = ReadFiniteFloat(tbl, norm_key);
        if (!norm) return false;
        out_pivot = *norm;
    }
    return std::isfinite(out_pivot) && out_pivot >= 0.0f && out_pivot <= 1.0f;
}

[[nodiscard]] bool ReadSpriteRectField(const toml::Table& tbl, StrView primary, StrView alias, bool positive_only,
                                       u32& out_value) noexcept {
    const auto raw = tbl.GetI64(primary).has_value() ? tbl.GetI64(primary) : tbl.GetI64(alias);
    if (!raw) return false;
    if (positive_only ? (*raw <= 0) : (*raw < 0)) return false;
    const auto cast = CheckedCast<u32>(*raw);
    if (!cast) return false;
    out_value = *cast;
    return true;
}

[[nodiscard]] Expected<SpriteFrameMeta, SemanticError> ParseOneSpriteFrame(const toml::Table& tbl, u32 albedo_w,
                                                                           u32 albedo_h) {
    u32 x = 0u;
    u32 y = 0u;
    u32 w = 0u;
    u32 h = 0u;
    if (!ReadSpriteRectField(tbl, "x", {}, false, x) || !ReadSpriteRectField(tbl, "y", {}, false, y) ||
        !ReadSpriteRectField(tbl, "w", "width", true, w) || !ReadSpriteRectField(tbl, "h", "height", true, h)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    const auto x_end = CheckedAdd(x, w);
    const auto y_end = CheckedAdd(y, h);
    if (!x_end || !y_end || *x_end > albedo_w || *y_end > albedo_h) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    f32 pivot_x = kDefaultPivot;
    f32 pivot_y = kDefaultPivot;
    if (!ReadSpritePivotAxis(tbl, "pivot_px_x", "pivot_x", w, pivot_x) ||
        !ReadSpritePivotAxis(tbl, "pivot_px_y", "pivot_y", h, pivot_y)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    const f32 inv_w = 1.0f / static_cast<f32>(albedo_w);
    const f32 inv_h = 1.0f / static_cast<f32>(albedo_h);
    return SpriteFrameMeta{
        .x = x,
        .y = y,
        .width = w,
        .height = h,
        .pivot_x = pivot_x,
        .pivot_y = pivot_y,
        .u0 = static_cast<f32>(x) * inv_w,
        .v0 = static_cast<f32>(y) * inv_h,
        .u1 = static_cast<f32>(*x_end) * inv_w,
        .v1 = static_cast<f32>(*y_end) * inv_h,
    };
}

[[nodiscard]] bool ReadMaterialTexSlot(const toml::Table& tbl, StrView key, Str& out_path) {
    const toml::Value* val = tbl.find(key);
    if (val == nullptr) return true;
    const auto str = val->AsString();
    if (!str) return false;
    if (str->empty()) return true;
    if (!IsSafeConfinedRelativeRef(*str)) return false;
    out_path = Str(*str);
    return true;
}

[[nodiscard]] bool ReadMaterialFactorSlot(const toml::Table& tbl, StrView key, f32& out_factor) {
    const toml::Value* val = tbl.find(key);
    if (val == nullptr || val->IsString()) return true;
    const auto f = ReadFiniteFloat(tbl, key);
    if (!f || *f < 0.0f || *f > 1.0f) return false;
    out_factor = *f;
    return true;
}

[[nodiscard]] bool ValidateCgltfModelBuffers(cgltf_data& data, const SemanticVfs* vfs,
                                             const SemanticResolution* parent_res,
                                             std::vector<std::vector<byte>>& owned_buffers, SemanticError& err_out) {
    if (data.buffers_count > StaticMeshAsset::kMaxBuffers) {
        err_out = SemanticError::BudgetExceeded;
        return false;
    }
    usize total_bytes = 0u;
    owned_buffers.reserve(data.buffers_count);
    for (usize i = 0u; i < data.buffers_count; ++i) {
        cgltf_buffer& buf = data.buffers[i];
        if (buf.uri == nullptr) {
            if (data.bin == nullptr || buf.size > data.bin_size) {
                err_out = SemanticError::ValidationFailed;
                return false;
            }
            buf.data = const_cast<void*>(data.bin);
            continue;
        }
        const StrView uri{buf.uri};
        if (!IsSafeConfinedRelativeRef(uri)) {
            err_out = SemanticError::CrossMountEscape;
            return false;
        }
        if (vfs == nullptr || parent_res == nullptr) {
            err_out = SemanticError::CrossMountEscape;
            return false;
        }
        const usize remaining = kMaxModelAssetBytes > total_bytes ? (kMaxModelAssetBytes - total_bytes) : 0u;
        auto bytes = vfs->ReadConfinedSibling(*parent_res, uri, remaining);
        if (!bytes) {
            err_out = bytes.error() == SemanticError::NotFound ? SemanticError::CrossMountEscape : bytes.error();
            return false;
        }
        if (bytes->size() < buf.size) {
            err_out = SemanticError::ValidationFailed;
            return false;
        }
        total_bytes += bytes->size();
        owned_buffers.push_back(std::move(*bytes));
        buf.data = owned_buffers.back().data();
    }
    return true;
}

[[nodiscard]] bool ValidateCgltfModelImages(const cgltf_data& data, const SemanticVfs* vfs,
                                            const SemanticResolution* parent_res, std::vector<Str>& image_paths,
                                            SemanticError& err_out) {
    if (data.images_count > StaticMeshAsset::kMaxImages) {
        err_out = SemanticError::BudgetExceeded;
        return false;
    }
    for (usize i = 0u; i < data.images_count; ++i) {
        const cgltf_image& img = data.images[i];
        if (img.uri == nullptr) continue;
        const StrView uri{img.uri};
        if (!IsSafeConfinedRelativeRef(uri)) {
            err_out = SemanticError::CrossMountEscape;
            return false;
        }
        if (vfs != nullptr && parent_res != nullptr) {
            auto resolved = ResolveConfinedSiblingPath(parent_res->path, uri);
            if (!resolved || parent_res->owner == nullptr ||
                vfs->Generation(parent_res->mount_id) != parent_res->generation) {
                err_out = SemanticError::CrossMountEscape;
                return false;
            }
            const auto st = parent_res->owner->Stat(*resolved);
            if (!st || st->directory) {
                err_out = SemanticError::CrossMountEscape;
                return false;
            }
            image_paths.push_back(std::move(*resolved));
        } else {
            image_paths.emplace_back(uri);
        }
    }
    return true;
}

[[nodiscard]] const cgltf_accessor* FindPrimitiveAttribute(const cgltf_primitive& prim, cgltf_attribute_type type,
                                                           cgltf_int index = 0) noexcept {
    for (usize i = 0u; i < prim.attributes_count; ++i) {
        const cgltf_attribute& attr = prim.attributes[i];
        if (attr.type == type && attr.index == index) return attr.data;
    }
    return nullptr;
}

[[nodiscard]] bool ReadVertexAttributes(const cgltf_accessor* pos_acc, const cgltf_accessor* uv_acc,
                                        const cgltf_accessor* col_acc, const cgltf_accessor* nrm_acc, usize v_idx,
                                        StaticMeshVertex& out_v) noexcept {
    std::array<f32, kVec3Components> p{0.0f, 0.0f, 0.0f};
    if (cgltf_accessor_read_float(pos_acc, v_idx, p.data(), kVec3Components) == 0) return false;
    if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return false;
    out_v.position = Vec3{p[0], p[1], p[2]};

    if (uv_acc != nullptr) {
        std::array<f32, kVec2Components> uv{0.0f, 0.0f};
        if (cgltf_accessor_read_float(uv_acc, v_idx, uv.data(), kVec2Components) == 0 || !std::isfinite(uv[0]) ||
            !std::isfinite(uv[1])) {
            return false;
        }
        out_v.uv = Vec2{uv[0], uv[1]};
    }
    if (col_acc != nullptr) {
        std::array<f32, kVec4Components> c{1.0f, 1.0f, 1.0f, 1.0f};
        const usize comps = col_acc->type == cgltf_type_vec3 ? kVec3Components : kVec4Components;
        if (cgltf_accessor_read_float(col_acc, v_idx, c.data(), comps) == 0 || !std::isfinite(c[0]) ||
            !std::isfinite(c[1]) || !std::isfinite(c[2]) || !std::isfinite(c[kAlphaComponentIndex])) {
            return false;
        }
        out_v.color = Vec4{c[0], c[1], c[2], c[kAlphaComponentIndex]};
    }
    if (nrm_acc != nullptr) {
        std::array<f32, kVec3Components> n{0.0f, 1.0f, 0.0f};
        if (cgltf_accessor_read_float(nrm_acc, v_idx, n.data(), kVec3Components) == 0 || !std::isfinite(n[0]) ||
            !std::isfinite(n[1]) || !std::isfinite(n[2])) {
            return false;
        }
        out_v.normal = Vec3{n[0], n[1], n[2]};
    }
    return true;
}

[[nodiscard]] SemanticError ExtractPrimitive(const cgltf_primitive& prim, StaticMeshAsset& out) {
    if (prim.type != cgltf_primitive_type_triangles) return SemanticError::ValidationFailed;
    const cgltf_accessor* pos_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_position);
    if (pos_acc == nullptr || pos_acc->count == 0u || pos_acc->type != cgltf_type_vec3) {
        return SemanticError::ValidationFailed;
    }
    const cgltf_accessor* uv_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_texcoord);
    const cgltf_accessor* col_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_color);
    const cgltf_accessor* nrm_acc = FindPrimitiveAttribute(prim, cgltf_attribute_type_normal);

    const auto next_verts = CheckedAdd(out.vertices.size(), pos_acc->count);
    if (!next_verts || *next_verts > StaticMeshAsset::kMaxVertices) return SemanticError::BudgetExceeded;

    const usize index_count = prim.indices != nullptr ? prim.indices->count : pos_acc->count;
    if (index_count == 0u || (index_count % kTriangleVertices) != 0u) return SemanticError::ValidationFailed;
    const auto next_indices = CheckedAdd(out.indices.size(), index_count);
    if (!next_indices || *next_indices > StaticMeshAsset::kMaxIndices) return SemanticError::BudgetExceeded;

    const auto base_vertex = static_cast<u32>(out.vertices.size());
    out.vertices.reserve(*next_verts);
    for (usize i = 0u; i < pos_acc->count; ++i) {
        StaticMeshVertex v{};
        if (!ReadVertexAttributes(pos_acc, uv_acc, col_acc, nrm_acc, i, v)) {
            return SemanticError::ValidationFailed;
        }
        out.vertices.push_back(v);
    }

    out.indices.reserve(*next_indices);
    for (usize i = 0u; i < index_count; ++i) {
        const usize raw_idx = prim.indices != nullptr ? cgltf_accessor_read_index(prim.indices, i) : i;
        if (raw_idx >= pos_acc->count) return SemanticError::ValidationFailed;
        out.indices.push_back(base_vertex + static_cast<u32>(raw_idx));
    }
    return SemanticError::None;
}

[[nodiscard]] Expected<StaticMeshAsset, SemanticError> ParseCgltfModel(ByteSpan raw, const SemanticVfs* vfs,
                                                                       const SemanticResolution* parent_res) {
    if (raw.empty() || raw.size() > kMaxGlbFileBytes) return std::unexpected(SemanticError::BudgetExceeded);

    cgltf_options opts{};
    cgltf_data* data = nullptr;
    if (cgltf_parse(&opts, raw.data(), raw.size(), &data) != cgltf_result_success || data == nullptr) {
        return std::unexpected(SemanticError::ParseFailed);
    }
    auto free_guard = raii::MakeScopeExit([&data]() noexcept {
        if (data != nullptr) cgltf_free(data);
    });

    StaticMeshAsset out{};
    if (parent_res != nullptr) {
        out.path = parent_res->path;
        out.pack_id = parent_res->pack_id;
    }

    std::vector<std::vector<byte>> owned_buffers;
    SemanticError err = SemanticError::None;
    if (!ValidateCgltfModelBuffers(*data, vfs, parent_res, owned_buffers, err) ||
        !ValidateCgltfModelImages(*data, vfs, parent_res, out.image_paths, err)) {
        return std::unexpected(err);
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        return std::unexpected(SemanticError::ValidationFailed);
    }

    for (usize m = 0u; m < data->meshes_count; ++m) {
        const cgltf_mesh& mesh = data->meshes[m];
        for (usize p = 0u; p < mesh.primitives_count; ++p) {
            const SemanticError prim_err = ExtractPrimitive(mesh.primitives[p], out);
            if (prim_err != SemanticError::None) return std::unexpected(prim_err);
        }
    }
    if (out.vertices.empty() || out.indices.empty()) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    return out;
}

} // namespace

const SemanticNamespaceSpec& GetSemanticNamespaceSpec(SemanticNamespace ns) noexcept {
    const auto idx = static_cast<usize>(ns);
    return kSemanticSpecs[idx < kSemanticSpecs.size() ? idx : kSemanticSpecs.size() - 1u];
}

Span<const SemanticNamespaceSpec> AllSemanticNamespaceSpecs() noexcept {
    return kSemanticSpecs;
}

Opt<SemanticNamespace> ClassifySemanticPath(StrView virtual_path) noexcept {
    const Str lower = ToLowerAscii(NormalizeMatchPath(virtual_path));
    for (const auto& spec : kSemanticSpecs) {
        if (lower.starts_with(spec.prefix)) return spec.ns;
    }
    return std::nullopt;
}

bool IsSafeConfinedRelativeRef(StrView ref) noexcept {
    if (ref.empty() || ref.front() == '/' || ref.front() == '\\') return false;
    for (const char ch : ref) {
        const auto uch = static_cast<u8>(ch);
        if (uch < kAsciiMinPrintable || uch == kAsciiDel || ch == '\\' || ch == ':' || ch == '%' || ch == '?' ||
            ch == '#') {
            return false;
        }
    }
    usize pos = 0u;
    while (pos <= ref.size()) {
        const usize next = ref.find('/', pos);
        const StrView seg = next == StrView::npos ? ref.substr(pos) : ref.substr(pos, next - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        if (next == StrView::npos) break;
        pos = next + 1u;
    }
    return true;
}

Expected<Str, SemanticError> BuildSemanticPath(SemanticNamespace ns, StrView logical_id, StrView extension) {
    if (!IsSafeConfinedRelativeRef(logical_id)) return std::unexpected(SemanticError::InvalidPath);
    const auto& spec = GetSemanticNamespaceSpec(ns);
    Str joined;
    joined.reserve(spec.prefix.size() + logical_id.size() + extension.size());
    if (!StartsWithIgnoreCaseAscii(logical_id, spec.prefix)) {
        joined.append(spec.prefix);
    }
    joined.append(logical_id);
    joined.append(extension);
    auto normalized = io::NormalizePath(joined);
    if (!normalized || !normalized->starts_with(spec.prefix)) {
        return std::unexpected(SemanticError::InvalidPath);
    }
    return std::move(*normalized);
}

Expected<std::vector<SemanticCandidate>, SemanticError>
BuildSemanticCandidates(SemanticNamespace ns, StrView logical_id, MovieResolveOptions movie_opts) {
    if (ns == SemanticNamespace::Movies && !movie_opts.av1_capable) {
        return std::unexpected(SemanticError::UnsupportedCapability);
    }
    if (!IsSafeConfinedRelativeRef(logical_id)) {
        return std::unexpected(SemanticError::InvalidPath);
    }
    const auto& spec = GetSemanticNamespaceSpec(ns);
    StrView id_body = logical_id;
    if (StartsWithIgnoreCaseAscii(id_body, spec.prefix)) {
        id_body.remove_prefix(spec.prefix.size());
    }
    if (!IsSafeConfinedRelativeRef(id_body)) {
        return std::unexpected(SemanticError::InvalidPath);
    }

    for (const StrView ext : spec.extensions) {
        if (EndsWithIgnoreCaseAscii(id_body, ext)) {
            auto built = BuildSemanticPath(ns, id_body);
            if (!built) return std::unexpected(built.error());
            return std::vector<SemanticCandidate>{SemanticCandidate{std::move(*built), ext}};
        }
    }

    std::vector<SemanticCandidate> out;
    out.reserve(spec.extensions.size());
    for (const StrView ext : spec.extensions) {
        auto built = BuildSemanticPath(ns, id_body, ext);
        if (!built) return std::unexpected(built.error());
        out.push_back(SemanticCandidate{std::move(*built), ext});
    }
    return out;
}

Expected<Str, SemanticError> ResolveConfinedSiblingPath(StrView parent_virtual_path, StrView sibling_ref) {
    if (!IsSafeConfinedRelativeRef(sibling_ref)) return std::unexpected(SemanticError::CrossMountEscape);
    const auto norm_parent = io::NormalizePath(parent_virtual_path);
    if (!norm_parent) return std::unexpected(SemanticError::InvalidPath);
    const usize slash = norm_parent->rfind('/');
    Str joined;
    if (slash != Str::npos) {
        joined.append(norm_parent->data(), slash + 1u);
    }
    joined.append(sibling_ref);
    auto norm_child = io::NormalizePath(joined);
    if (!norm_child) return std::unexpected(SemanticError::CrossMountEscape);
    return std::move(*norm_child);
}

struct SemanticVfs::Impl {
    struct MountEntry {
        io::Vfs::mount_id id = 0u;
        i32 priority = 0;
        u64 seq = 0u;
        u64 generation = 1u;
        Str pack_id;
        std::shared_ptr<const io::Mount> provider;
    };

    struct PublishedMounts {
        u64 published_generation = 0u;
        std::vector<MountEntry> mounts;
    };

    mutable std::shared_mutex mutex;
    std::shared_ptr<const PublishedMounts> published = std::make_shared<const PublishedMounts>();
    io::Vfs::mount_id next_id = 1u;
    u64 next_seq = 1u;

    [[nodiscard]] std::shared_ptr<const PublishedMounts> CurrentSnapshot() const noexcept {
        std::shared_lock lock(mutex);
        return published;
    }
};

SemanticVfs::SemanticVfs() : m_impl(MakeHeapBox<Impl>()) {}
SemanticVfs::~SemanticVfs() = default;

io::Vfs::mount_id SemanticVfs::AddMount(std::shared_ptr<const io::Mount> provider, i32 priority, Str pack_id) {
    std::unique_lock lock(m_impl->mutex);
    const io::Vfs::mount_id id = m_impl->next_id++;
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    ++next->published_generation;
    next->mounts.push_back(
        Impl::MountEntry{id, priority, m_impl->next_seq++, 1u, std::move(pack_id), std::move(provider)});
    std::ranges::sort(next->mounts, [](const Impl::MountEntry& a, const Impl::MountEntry& b) noexcept {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.seq > b.seq;
    });
    m_impl->published = std::move(next);
    return id;
}

bool SemanticVfs::RemoveMount(io::Vfs::mount_id id) {
    std::unique_lock lock(m_impl->mutex);
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    const usize removed = std::erase_if(next->mounts, [id](const Impl::MountEntry& e) noexcept { return e.id == id; });
    if (removed == 0u) return false;
    ++next->published_generation;
    m_impl->published = std::move(next);
    return true;
}

bool SemanticVfs::BumpGeneration(io::Vfs::mount_id id) {
    std::unique_lock lock(m_impl->mutex);
    auto next = std::make_shared<Impl::PublishedMounts>(*m_impl->published);
    bool updated = false;
    for (auto& e : next->mounts) {
        if (e.id == id) {
            ++e.generation;
            updated = true;
            break;
        }
    }
    if (!updated) return false;
    ++next->published_generation;
    m_impl->published = std::move(next);
    return true;
}

u64 SemanticVfs::Generation(io::Vfs::mount_id id) const noexcept {
    const auto snap = m_impl->CurrentSnapshot();
    return snap ? FindMountGeneration(snap->mounts, id) : 0u;
}

u64 SemanticVfs::PublishedGeneration() const noexcept {
    const auto snap = m_impl->CurrentSnapshot();
    return snap ? snap->published_generation : 0u;
}

io::Vfs SemanticVfs::BuildVfs() const {
    const auto snap = m_impl->CurrentSnapshot();
    io::Vfs out;
    if (!snap) return out;
    for (const auto& e : snap->mounts) {
        (void)out.Add(e.provider, e.priority);
    }
    return out;
}

Expected<SemanticResolution, SemanticError> SemanticVfs::Resolve(SemanticNamespace ns, StrView logical_id,
                                                                 MovieResolveOptions movie_opts) const {
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    if (!candidates) return std::unexpected(candidates.error());
    const auto snap = m_impl->CurrentSnapshot();
    if (!snap) return std::unexpected(SemanticError::NotFound);

    return ResolveMountFirst(
        snap->mounts, Span<const SemanticCandidate>{*candidates},
        [](const Impl::MountEntry& e) noexcept { return e.priority; },
        [](const Impl::MountEntry& e) noexcept -> const std::shared_ptr<const io::Mount>& { return e.provider; },
        [ns](const Impl::MountEntry& e, const SemanticCandidate& cand, u64 size) {
            return SemanticResolution{ns, cand.path, cand.extension, e.id, e.generation, e.pack_id, size, e.provider};
        });
}

Expected<std::unique_ptr<io::ByteSource>, SemanticError> SemanticVfs::OpenPrimary(const SemanticResolution& res,
                                                                                  usize max_bytes) const {
    if (!res.owner || Generation(res.mount_id) != res.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(res.ns).max_asset_bytes : max_bytes;
    auto opened = res.owner->Open(res.path);
    if (!opened) {
        return std::unexpected(opened.error() == io::VfsError::NotFound ? SemanticError::NotFound
                                                                        : SemanticError::IoFailed);
    }
    if (limit > 0u && (*opened)->size() > static_cast<u64>(limit)) {
        return std::unexpected(SemanticError::BudgetExceeded);
    }
    return std::move(*opened);
}

Expected<std::vector<byte>, SemanticError> SemanticVfs::ReadPrimary(const SemanticResolution& res,
                                                                    usize max_bytes) const {
    if (!res.owner || Generation(res.mount_id) != res.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(res.ns).max_asset_bytes : max_bytes;
    return ReadBoundedFromMount(*res.owner, res.path, limit);
}

Expected<std::vector<byte>, SemanticError>
SemanticVfs::ReadConfinedSibling(const SemanticResolution& parent, StrView sibling_ref, usize max_bytes) const {
    const auto snap = m_impl->CurrentSnapshot();
    if (!parent.owner || !snap || FindMountGeneration(snap->mounts, parent.mount_id) != parent.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    if (!IsSafeConfinedRelativeRef(sibling_ref)) return std::unexpected(SemanticError::CrossMountEscape);

    Str target_path;
    if (StartsWithIgnoreCaseAscii(sibling_ref, "assets/")) {
        auto norm = io::NormalizePath(sibling_ref);
        if (!norm || !ClassifySemanticPath(*norm).has_value()) {
            return std::unexpected(SemanticError::CrossMountEscape);
        }
        target_path = std::move(*norm);
    } else {
        auto resolved = ResolveConfinedSiblingPath(parent.path, sibling_ref);
        if (!resolved) return std::unexpected(resolved.error());
        target_path = std::move(*resolved);
    }

    const usize limit = max_bytes == 0u ? GetSemanticNamespaceSpec(parent.ns).max_asset_bytes : max_bytes;
    auto read = ReadBoundedFromMount(*parent.owner, target_path, limit);
    if (!read && read.error() == SemanticError::NotFound) {
        for (const auto& m : snap->mounts) {
            if (m.id == parent.mount_id || !m.provider) continue;
            const auto other = m.provider->Stat(target_path);
            if (other && !other->directory) return std::unexpected(SemanticError::CrossMountEscape);
        }
    }
    return read;
}

Expected<SemanticResolution, SemanticError>
SemanticVfs::ResolveConfinedOverlayAsset(const SemanticResolution& overlay_doc, StrView ref_path,
                                         SemanticNamespace expected_ns) const {
    const auto snap = m_impl->CurrentSnapshot();
    if (overlay_doc.ns != SemanticNamespace::Overlays || !overlay_doc.owner || !snap ||
        FindMountGeneration(snap->mounts, overlay_doc.mount_id) != overlay_doc.generation) {
        return std::unexpected(SemanticError::CrossMountEscape);
    }
    if (!IsSafeConfinedRelativeRef(ref_path)) return std::unexpected(SemanticError::CrossMountEscape);

    Str target_path;
    if (StartsWithIgnoreCaseAscii(ref_path, "assets/")) {
        auto norm = io::NormalizePath(ref_path);
        if (!norm || ClassifySemanticPath(*norm) != Opt<SemanticNamespace>{expected_ns}) {
            return std::unexpected(SemanticError::CrossMountEscape);
        }
        target_path = std::move(*norm);
    } else {
        auto resolved = ResolveConfinedSiblingPath(overlay_doc.path, ref_path);
        if (!resolved) return std::unexpected(resolved.error());
        target_path = std::move(*resolved);
    }

    const auto st = overlay_doc.owner->Stat(target_path);
    if (!st || st->directory) {
        for (const auto& m : snap->mounts) {
            if (m.id == overlay_doc.mount_id || !m.provider) continue;
            const auto other = m.provider->Stat(target_path);
            if (other && !other->directory) return std::unexpected(SemanticError::CrossMountEscape);
        }
        return std::unexpected(SemanticError::NotFound);
    }
    return SemanticResolution{
        expected_ns, std::move(target_path), {}, overlay_doc.mount_id, overlay_doc.generation, overlay_doc.pack_id,
        st->size,    overlay_doc.owner};
}

Expected<VfsSemanticHit, SemanticError> ResolveSemanticPath(const io::Vfs& vfs, SemanticNamespace ns,
                                                            StrView logical_id, MovieResolveOptions movie_opts) {
    auto candidates = BuildSemanticCandidates(ns, logical_id, movie_opts);
    if (!candidates) return std::unexpected(candidates.error());

    // Unified mount-first precedence: highest-priority mount wins regardless of extension;
    // within a winning mount, preferred extension order selects the asset.
    auto hit = ResolveMountFirst(
        vfs.Mounts(), Span<const SemanticCandidate>{*candidates},
        [](const io::Vfs::Slot& s) noexcept { return s.priority; },
        [](const io::Vfs::Slot& s) noexcept -> const std::shared_ptr<const io::Mount>& { return s.provider; },
        [](const io::Vfs::Slot& s, const SemanticCandidate& cand, u64 size) {
            return VfsSemanticHit{cand.path, cand.extension, s.id, size};
        });
    if (!hit) return hit;

    // Respect io::Vfs ancestor-file hiding rules if a higher mount hides the winning path.
    const auto verified = vfs.Resolve(hit->path);
    if (!verified) {
        if (verified.error() == io::VfsError::Ambiguous) return std::unexpected(SemanticError::Ambiguous);
        if (verified.error() == io::VfsError::NotFound) return std::unexpected(SemanticError::NotFound);
        return std::unexpected(SemanticError::IoFailed);
    }
    if (verified->info.directory || verified->mount != hit->mount_id) {
        return std::unexpected(SemanticError::NotFound);
    }
    return hit;
}

Expected<std::vector<byte>, SemanticError> ReadConfinedVfsSibling(const io::Vfs& vfs, io::Vfs::mount_id owner_mount,
                                                                  StrView parent_virtual_path, StrView sibling_ref,
                                                                  usize max_bytes) {
    auto target = ResolveConfinedSiblingPath(parent_virtual_path, sibling_ref);
    if (!target) return std::unexpected(target.error());
    const auto resolved = vfs.Resolve(*target);
    if (!resolved) {
        return std::unexpected(resolved.error() == io::VfsError::NotFound ? SemanticError::NotFound
                                                                          : SemanticError::IoFailed);
    }
    if (resolved->info.directory) return std::unexpected(SemanticError::NotFound);
    if (resolved->mount != owner_mount) return std::unexpected(SemanticError::CrossMountEscape);
    if (max_bytes > 0u && resolved->info.size > static_cast<u64>(max_bytes)) {
        return std::unexpected(SemanticError::BudgetExceeded);
    }
    auto opened = vfs.Open(*target);
    if (!opened) return std::unexpected(SemanticError::IoFailed);
    std::vector<byte> out(static_cast<usize>(resolved->info.size));
    if (!out.empty() && !io::ReadExact(**opened, 0u, MutByteSpan{out})) {
        return std::unexpected(SemanticError::IoFailed);
    }
    return out;
}

Expected<DecodedTextureAsset, SemanticError> LoadSemanticTexture(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Textures, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    return DecodeTextureBytes(ByteSpan{*bytes}, res->path, res->pack_id, res->extension);
}

Expected<SpriteMeta, SemanticError> ParseSpriteMetaToml(StrView toml_text, u32 albedo_width, u32 albedo_height) {
    if (!ImageDimensionsAllowed(albedo_width, albedo_height)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("sprite") != nullptr ? *parsed->GetTable("sprite") : *parsed;

    SpriteMeta meta{};
    meta.albedo_width = albedo_width;
    meta.albedo_height = albedo_height;
    if (root.find("fps") != nullptr) {
        const auto fps = ReadFiniteFloat(root, "fps");
        if (!fps || *fps <= 0.0f || *fps > SpriteMeta::kMaxFps) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        meta.fps = *fps;
    }
    if (root.find("brightmap") != nullptr) {
        const auto bm = root.GetString("brightmap");
        if (!bm || (!bm->empty() && !IsSafeConfinedRelativeRef(*bm))) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        meta.brightmap = Str(*bm);
    }

    const toml::Array* frames = root.GetArray("frames");
    if (frames == nullptr || frames->empty() || frames->size() > SpriteMeta::kMaxFrames) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    meta.frames.reserve(frames->size());
    for (const auto& elem : *frames) {
        const toml::Table* ft = elem.AsTable();
        if (ft == nullptr) return std::unexpected(SemanticError::ValidationFailed);
        auto frame = ParseOneSpriteFrame(*ft, albedo_width, albedo_height);
        if (!frame) return std::unexpected(frame.error());
        meta.frames.push_back(*frame);
    }
    return meta;
}

Expected<DecodedSpriteAsset, SemanticError> LoadSemanticSprite(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Sprites, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    auto albedo = DecodeTextureBytes(ByteSpan{*bytes}, res->path, res->pack_id, res->extension);
    if (!albedo) return std::unexpected(albedo.error());

    DecodedSpriteAsset out{};
    out.albedo = std::move(*albedo);

    const Str stem = StripExtensionStem(res->path, res->extension);
    const usize slash = stem.rfind('/');
    const Str meta_file = (slash == Str::npos ? stem : stem.substr(slash + 1u)) + ".meta.toml";
    auto meta_bytes = vfs.ReadConfinedSibling(*res, meta_file, kMaxSpriteMetaBytes);
    if (!meta_bytes) {
        if (meta_bytes.error() != SemanticError::NotFound) return std::unexpected(meta_bytes.error());
        out.meta.albedo_width = out.albedo.width;
        out.meta.albedo_height = out.albedo.height;
        out.meta.frames.push_back(SpriteFrameMeta{0u, 0u, out.albedo.width, out.albedo.height, kDefaultPivot,
                                                  kDefaultPivot, 0.0f, 0.0f, 1.0f, 1.0f});
        return out;
    }

    const StrView meta_text{reinterpret_cast<const char*>(meta_bytes->data()), meta_bytes->size()};
    auto parsed_meta = ParseSpriteMetaToml(meta_text, out.albedo.width, out.albedo.height);
    if (!parsed_meta) return std::unexpected(parsed_meta.error());
    if (!parsed_meta->brightmap.empty()) {
        auto bm_bytes = vfs.ReadConfinedSibling(*res, parsed_meta->brightmap, kMaxSpriteAssetBytes);
        if (!bm_bytes) return std::unexpected(bm_bytes.error());
        auto bm = DecodeTextureBytes(ByteSpan{*bm_bytes}, parsed_meta->brightmap, res->pack_id, {});
        if (!bm || bm->width != out.albedo.width || bm->height != out.albedo.height) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
        out.brightmap = std::move(*bm);
    }
    out.meta = std::move(*parsed_meta);
    return out;
}

Expected<StaticMeshAsset, SemanticError> ParseStaticGlb(ByteSpan glb_bytes) {
    return ParseCgltfModel(glb_bytes, nullptr, nullptr);
}

Expected<StaticMeshAsset, SemanticError> LoadSemanticModel(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Models, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    return ParseCgltfModel(ByteSpan{*bytes}, &vfs, &*res);
}

Expected<MaterialAsset, SemanticError> ParseMaterialToml(StrView toml_text) {
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("material") != nullptr ? *parsed->GetTable("material") : *parsed;

    MaterialAsset mat{};
    mat.from_manifest = true;
    if (!ReadMaterialTexSlot(root, "albedo", mat.albedo) || !ReadMaterialTexSlot(root, "normal", mat.normal) ||
        !ReadMaterialTexSlot(root, "brightmap", mat.brightmap)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (root.find("roughness") != nullptr) {
        if (root.find("roughness")->IsString()) {
            if (!ReadMaterialTexSlot(root, "roughness", mat.roughness)) {
                return std::unexpected(SemanticError::ValidationFailed);
            }
        } else if (!ReadMaterialFactorSlot(root, "roughness", mat.roughness_factor)) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
    }
    if (root.find("metallic") != nullptr) {
        if (root.find("metallic")->IsString()) {
            if (!ReadMaterialTexSlot(root, "metallic", mat.metallic)) {
                return std::unexpected(SemanticError::ValidationFailed);
            }
        } else if (!ReadMaterialFactorSlot(root, "metallic", mat.metallic_factor)) {
            return std::unexpected(SemanticError::ValidationFailed);
        }
    }
    if (!ReadMaterialFactorSlot(root, "roughness_factor", mat.roughness_factor) ||
        !ReadMaterialFactorSlot(root, "metallic_factor", mat.metallic_factor) ||
        !ReadMaterialFactorSlot(root, "alpha_cutoff", mat.alpha_cutoff)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto* mode_val = root.find("alpha_mode"); mode_val != nullptr) {
        const auto mode = mode_val->AsString();
        if (!mode) return std::unexpected(SemanticError::ValidationFailed);
        if (EqualsIgnoreCaseAscii(*mode, "opaque")) {
            mat.alpha_mode = MaterialAlphaMode::Opaque;
        } else if (EqualsIgnoreCaseAscii(*mode, "mask")) {
            mat.alpha_mode = MaterialAlphaMode::Mask;
        } else if (EqualsIgnoreCaseAscii(*mode, "blend")) {
            mat.alpha_mode = MaterialAlphaMode::Blend;
        } else {
            return std::unexpected(SemanticError::ValidationFailed);
        }
    }
    return mat;
}

Expected<MaterialAsset, SemanticError> LoadSemanticMaterial(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Materials, logical_id);
    if (!res) {
        if (res.error() == SemanticError::NotFound) return MakeFlatFallbackMaterial();
        return std::unexpected(res.error());
    }
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    const StrView text{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    return ParseMaterialToml(text);
}

namespace {

[[nodiscard]] bool ParseFontKindField(const toml::Table& root, FontAtlasMeta& meta) noexcept {
    const auto kind_str = root.GetString("kind").has_value() ? root.GetString("kind") : root.GetString("format");
    if (!kind_str) return false;
    if (EqualsIgnoreCaseAscii(*kind_str, "r8unorm") || EqualsIgnoreCaseAscii(*kind_str, "r8_coverage") ||
        EqualsIgnoreCaseAscii(*kind_str, "scalar")) {
        meta.kind = FontAtlasKind::ScalarCoverageR8;
        meta.channels = 1u;
        meta.linear_color = true;
        return true;
    }
    if (EqualsIgnoreCaseAscii(*kind_str, "msdf") || EqualsIgnoreCaseAscii(*kind_str, "msdf_rgb_linear")) {
        meta.kind = FontAtlasKind::MsdfRgbLinear;
        meta.channels = kMsdfChannelCount;
        meta.linear_color = true;
        return true;
    }
    return false;
}

[[nodiscard]] bool ParseFontChannelsAndDims(const toml::Table& root, FontAtlasMeta& meta) noexcept {
    if (const auto srgb = root.GetBool("srgb"); srgb && *srgb && meta.kind == FontAtlasKind::MsdfRgbLinear) {
        return false;
    }
    if (const auto ch = root.GetI64("channels")) {
        const bool ok_r8 = meta.kind == FontAtlasKind::ScalarCoverageR8 && *ch == 1;
        const bool ok_msdf = meta.kind == FontAtlasKind::MsdfRgbLinear &&
                             (std::cmp_equal(*ch, kMsdfChannelCount) || std::cmp_equal(*ch, kMtsdfChannelCount));
        if (!ok_r8 && !ok_msdf) return false;
        meta.channels = static_cast<u32>(*ch);
    }
    const auto w = root.GetI64("width");
    const auto h = root.GetI64("height");
    if (w || h) {
        if (!w || !h || *w <= 0 || *h <= 0 || !ImageDimensionsAllowed(static_cast<u64>(*w), static_cast<u64>(*h))) {
            return false;
        }
        meta.atlas_width = static_cast<u32>(*w);
        meta.atlas_height = static_cast<u32>(*h);
    }
    return true;
}

} // namespace

Expected<FontAtlasMeta, SemanticError> ParseFontAtlasMetaToml(StrView toml_text) {
    auto parsed = toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(SemanticError::ParseFailed);
    const toml::Table& root = parsed->GetTable("font") != nullptr ? *parsed->GetTable("font") : *parsed;

    FontAtlasMeta meta{};
    if (!ParseFontKindField(root, meta) || !ParseFontChannelsAndDims(root, meta)) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto atlas = root.GetString("atlas"); atlas && !atlas->empty()) {
        if (!IsSafeConfinedRelativeRef(*atlas)) return std::unexpected(SemanticError::ValidationFailed);
        meta.atlas_path = Str(*atlas);
    }
    if (const auto px = ReadFiniteFloat(root, "px_range")) meta.px_range = *px;
    if (meta.kind == FontAtlasKind::MsdfRgbLinear && meta.px_range <= 0.0f) {
        return std::unexpected(SemanticError::ValidationFailed);
    }
    if (const auto em = ReadFiniteFloat(root, "em_size"); em && *em > 0.0f) meta.em_size = *em;
    return meta;
}

Expected<FontAtlasMeta, SemanticError> LoadSemanticFontMeta(const SemanticVfs& vfs, StrView logical_id) {
    auto res = vfs.Resolve(SemanticNamespace::Fonts, logical_id);
    if (!res) return std::unexpected(res.error());
    auto bytes = vfs.ReadPrimary(*res);
    if (!bytes) return std::unexpected(bytes.error());
    const StrView text{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
    auto meta = ParseFontAtlasMetaToml(text);
    if (!meta) return std::unexpected(meta.error());
    if (!meta->atlas_path.empty()) {
        auto atlas = vfs.ReadConfinedSibling(*res, meta->atlas_path, kMaxFontAssetBytes);
        if (!atlas) return std::unexpected(atlas.error());
    }
    return meta;
}

} // namespace core
