#pragma once

// FormatAdapter registry and uncapped async AssetSystem residency cache.

#include <engine/core/math/matrix.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/overlay.hpp>

#include <functional>
#include <limits>
#include <memory>
#include <vector>

namespace io {
class AsyncVFS;
class ByteSource;
class Mount;
} // namespace io

namespace core {

using core::literals::operator""_id;

enum class AssetState : u8 {
    Pending = 0,
    Ready,
    Failed,
};

enum class AssetError : u8 {
    None = 0,
    UnknownFormat,
    VFSError,
    DecodeFailed,
    InvalidHandle,
};

struct AssetPayload {
    StrID format{};
    std::vector<byte> bytes;
    Str text;
    std::shared_ptr<const void> custom;
};

struct AssetSlot {};
using AssetHandle = Handle<AssetSlot>;

using FormatDecodeFn = std::function<Expected<AssetPayload, AssetError>(ByteSpan raw_bytes)>;

inline constexpr StrID kFormatRaw = "raw"_id;
inline constexpr StrID kFormatZstd = "zstd"_id;
inline constexpr StrID kFormatUtf8 = "utf8"_id;

// Thread-safe format adapter registry with built-in raw, zstd, and utf8 decoders.
class FormatRegistry {
public:
    FormatRegistry();
    ~FormatRegistry();

    FormatRegistry(const FormatRegistry&) = delete;
    FormatRegistry& operator=(const FormatRegistry&) = delete;

    void RegisterAdapter(StrID format, FormatDecodeFn fn);
    [[nodiscard]] bool HasAdapter(StrID format) const;
    [[nodiscard]] Expected<AssetPayload, AssetError> Decode(StrID format, ByteSpan raw_bytes) const;

private:
    struct Impl;
    HeapBox<Impl> m_impl;
};

// Uncapped async residency cache: deduplicates concurrent requests, tracks ref-counts,
// and supports live hot-reload via invalidate(asset_id).
class AssetSystem {
public:
    explicit AssetSystem(io::AsyncVFS& vfs);
    ~AssetSystem();

    AssetSystem(const AssetSystem&) = delete;
    AssetSystem& operator=(const AssetSystem&) = delete;

    void RegisterAdapter(StrID format, FormatDecodeFn fn);

    // Requests an asset asynchronously on JobSystem worker threads.
    // Concurrent or repeated requests for the same asset_id deduplicate and increment ref-count.
    [[nodiscard]] AssetHandle Request(StrID asset_id, StrView vfs_path, StrID format = kFormatRaw);

    [[nodiscard]] AssetState State(AssetHandle handle) const;
    [[nodiscard]] AssetError error(AssetHandle handle) const;
    [[nodiscard]] std::shared_ptr<const AssetPayload> get(AssetHandle handle) const;

    // Waits until handle is no longer Pending. Returns true if Ready.
    bool Wait(AssetHandle handle) const;

    // Releases one reference; evicts slot and bumps generation when ref-count reaches zero.
    void Release(AssetHandle handle);

    // Triggers an asynchronous reload of a resident asset for live hot-reload.
    // Returns true if the asset_id was resident and reload was scheduled.
    bool Invalidate(StrID asset_id);

    // Triggers asynchronous reloads for resident assets whose vfs_path matches
    // the exact path or a path-boundary-aligned relative suffix of vfs_path.
    // Returns the number of resident assets scheduled for reload.
    usize InvalidatePath(StrView vfs_path);

    // Triggers asynchronous reloads for all resident assets.
    // Returns the number of resident assets scheduled for reload.
    usize InvalidateAll();

    [[nodiscard]] usize ResidentCount() const;
    [[nodiscard]] u64 DispatchCount() const noexcept;
    [[nodiscard]] u64 InvalidationCount() const noexcept;

private:
    struct Impl;
    HeapBox<Impl> m_impl;
};

// Canonical 11-namespace semantic VFS compatibility matrix.
enum class SemanticNamespace : u8 {
    Textures = 0,
    Sprites,
    Models,
    Materials,
    Shaders,
    Audio,
    Fonts,
    Movies,
    Locales,
    Overlays,
    Data,
};

inline constexpr usize kSemanticNamespaceCount = 11u;

enum class SemanticError : u8 {
    None = 0,
    InvalidPath,
    NotFound,
    Ambiguous,
    UnsupportedCapability,
    CrossMountEscape,
    BudgetExceeded,
    ParseFailed,
    ValidationFailed,
    IoFailed,
};

struct SemanticNamespaceSpec {
    SemanticNamespace ns = SemanticNamespace::Data;
    StrView name;
    StrView prefix;
    Span<const StrView> extensions;
    usize max_asset_bytes = 0u;
};

[[nodiscard]] constexpr bool HasAv1MovieCapability() noexcept {
#if defined(ENGINE_HAS_AV1)
    return true;
#else
    return false;
#endif
}

struct MovieResolveOptions {
    bool av1_capable = HasAv1MovieCapability();
};

struct SemanticCandidate {
    Str path;
    StrView extension;
};

[[nodiscard]] const SemanticNamespaceSpec& GetSemanticNamespaceSpec(SemanticNamespace ns) noexcept;
[[nodiscard]] Span<const SemanticNamespaceSpec> AllSemanticNamespaceSpecs() noexcept;
[[nodiscard]] Opt<SemanticNamespace> ClassifySemanticPath(StrView virtual_path) noexcept;
[[nodiscard]] bool IsSafeConfinedRelativeRef(StrView ref) noexcept;
[[nodiscard]] Expected<Str, SemanticError> BuildSemanticPath(SemanticNamespace ns, StrView logical_id,
                                                             StrView extension = {});
[[nodiscard]] Expected<std::vector<SemanticCandidate>, SemanticError>
BuildSemanticCandidates(SemanticNamespace ns, StrView logical_id, MovieResolveOptions movie_opts = {});
[[nodiscard]] Expected<Str, SemanticError> ResolveConfinedSiblingPath(StrView parent_virtual_path, StrView sibling_ref);

// Resolved asset pinned to its winning mount and generation so dependent sibling files
// stay strictly confined to the same pack generation.
struct SemanticResolution {
    SemanticNamespace ns = SemanticNamespace::Data;
    Str path;
    StrView extension;
    io::Vfs::mount_id mount_id = 0u;
    u64 generation = 0u;
    Str pack_id;
    u64 size = 0u;
    std::shared_ptr<const io::Mount> owner;
};

// Priority-ordered semantic VFS: resolves the winning pack/mount BEFORE selecting a supported
// format within that mount, and confines sibling/nested reads to the same mount and generation.
class SemanticVfs {
public:
    SemanticVfs();
    ~SemanticVfs();

    SemanticVfs(const SemanticVfs&) = delete;
    SemanticVfs& operator=(const SemanticVfs&) = delete;

    io::Vfs::mount_id AddMount(std::shared_ptr<const io::Mount> provider, i32 priority, Str pack_id = {});
    bool RemoveMount(io::Vfs::mount_id id);
    bool BumpGeneration(io::Vfs::mount_id id);
    [[nodiscard]] u64 Generation(io::Vfs::mount_id id) const noexcept;
    [[nodiscard]] u64 PublishedGeneration() const noexcept;
    [[nodiscard]] io::Vfs BuildVfs() const;

    [[nodiscard]] Expected<SemanticResolution, SemanticError> Resolve(SemanticNamespace ns, StrView logical_id,
                                                                      MovieResolveOptions movie_opts = {}) const;

    [[nodiscard]] Expected<std::vector<byte>, SemanticError> ReadPrimary(const SemanticResolution& res,
                                                                         usize max_bytes = 0u) const;

    [[nodiscard]] Expected<std::vector<byte>, SemanticError>
    ReadConfinedSibling(const SemanticResolution& parent, StrView sibling_ref, usize max_bytes = 0u) const;

    [[nodiscard]] Expected<SemanticResolution, SemanticError>
    ResolveConfinedOverlayAsset(const SemanticResolution& overlay_doc, StrView ref_path,
                                SemanticNamespace expected_ns) const;

private:
    struct Impl;
    HeapBox<Impl> m_impl;
};

struct VfsSemanticHit {
    Str path;
    StrView extension;
    io::Vfs::mount_id mount_id = 0u;
    u64 size = 0u;
};

[[nodiscard]] Expected<VfsSemanticHit, SemanticError>
ResolveSemanticPath(const io::Vfs& vfs, SemanticNamespace ns, StrView logical_id, MovieResolveOptions movie_opts = {});

[[nodiscard]] Expected<VfsSemanticHit, SemanticError> ResolveSemanticPath(const io::Vfs& vfs,
                                                                          Span<const SemanticCandidate> candidates);

struct DecodedTextureMip {
    u32 width = 0u;
    u32 height = 0u;
    std::vector<byte> rgba8;
};

// Concrete semantic loaders and bounded parsers across the 11 namespaces.
struct DecodedTextureAsset {
    Str path;
    Str pack_id;
    u32 width = 0u;
    u32 height = 0u;
    u32 channels = 4u;
    u32 mip_count = 1u;
    u32 vk_format = 0u;
    bool from_ktx2 = false;
    // RG8 with an implicit blue channel. Explicit blue swizzles, even zero, are authored data.
    bool source_rg = false;
    std::vector<byte> rgba8;
    // Decoded levels 1..N in descending resolution. Level zero stays in rgba8.
    std::vector<DecodedTextureMip> additional_mips;
};

// Success guarantees tightly packed RGBA8 pixels for every declared level.
[[nodiscard]] Expected<DecodedTextureAsset, SemanticError>
DecodeTextureBytes(ByteSpan bytes, StrView path, StrView pack_id = {}, StrView extension = {});
[[nodiscard]] Expected<DecodedTextureAsset, SemanticError> LoadSemanticTexture(const SemanticVfs& vfs,
                                                                               StrView logical_id);

struct SpriteFrameMeta {
    u32 x = 0u;
    u32 y = 0u;
    u32 width = 0u;
    u32 height = 0u;
    f32 pivot_x = 0.5f;
    f32 pivot_y = 0.5f;
    f32 u0 = 0.0f;
    f32 v0 = 0.0f;
    f32 u1 = 1.0f;
    f32 v1 = 1.0f;
};

struct SpriteMeta {
    static constexpr f32 kDefaultFps = 12.0f;
    static constexpr f32 kMaxFps = 240.0f;
    static constexpr usize kMaxFrames = std::numeric_limits<usize>::max();

    f32 fps = kDefaultFps;
    u32 albedo_width = 0u;
    u32 albedo_height = 0u;
    Str brightmap;
    std::vector<SpriteFrameMeta> frames;
};

struct DecodedSpriteAsset {
    DecodedTextureAsset albedo;
    Opt<DecodedTextureAsset> brightmap;
    SpriteMeta meta;
};

[[nodiscard]] Expected<SpriteMeta, SemanticError> ParseSpriteMetaToml(StrView toml_text, u32 albedo_width,
                                                                      u32 albedo_height);
[[nodiscard]] Expected<DecodedSpriteAsset, SemanticError> LoadSemanticSprite(const SemanticVfs& vfs,
                                                                             StrView logical_id);

struct StaticMeshVertex {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Vec2 uv{0.0f, 0.0f};
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec4 tangent{}; // MikkTSpace, zero handedness when absent
    f32 shade = 1.0f;
};

struct MeshPrimitive {
    usize mesh = 0;
    usize first_index = 0;
    usize index_count = 0;
    Opt<usize> material;
};

struct MeshNode {
    Str name;
    Opt<usize> parent;
    Opt<usize> mesh;
    Mat4 local{1.0f};
    Mat4 world{1.0f};
};

struct AnimationTrack {
    usize node = 0;
    enum class Path : u8 { Translation, Rotation, Scale, Weights } path{};
    enum class Interpolation : u8 { Linear, Step, CubicSpline } interpolation{};
    std::vector<f32> times;
    std::vector<f32> values;
};

struct AnimationClip {
    Str name;
    std::vector<AnimationTrack> tracks;
};

struct StaticMeshAsset {
    static constexpr usize kMaxVertices = std::numeric_limits<usize>::max();
    static constexpr usize kMaxIndices = std::numeric_limits<usize>::max();
    static constexpr usize kMaxBuffers = std::numeric_limits<usize>::max();
    static constexpr usize kMaxImages = std::numeric_limits<usize>::max();

    Str path;
    Str pack_id;
    std::vector<StaticMeshVertex> vertices;
    std::vector<u32> indices;
    std::vector<Str> image_paths;
    std::vector<MeshPrimitive> primitives;
    std::vector<MeshNode> nodes;
    std::vector<AnimationClip> clips;
};

[[nodiscard]] Expected<StaticMeshAsset, SemanticError> ParseStaticGlb(ByteSpan glb_bytes, StrView shade_attribute = {});
[[nodiscard]] Expected<StaticMeshAsset, SemanticError> LoadSemanticModel(const SemanticVfs& vfs, StrView logical_id,
                                                                         StrView shade_attribute = {});

enum class MaterialAlphaMode : u8 {
    Opaque = 0,
    Mask,
    Blend,
};

struct MaterialAsset {
    Str albedo;
    Str normal;
    Str roughness;
    Str metallic;
    Str brightmap;
    Str orm;
    Str emissive;
    Str height;
    Str palette_lut;
    f32 roughness_factor = 1.0f;
    f32 metallic_factor = 0.0f;
    f32 alpha_cutoff = 0.5f;
    MaterialAlphaMode alpha_mode = MaterialAlphaMode::Opaque;
    bool from_manifest = false;
};

[[nodiscard]] Expected<MaterialAsset, SemanticError> ParseMaterialToml(StrView toml_text);
[[nodiscard]] Expected<MaterialAsset, SemanticError> LoadSemanticMaterial(const SemanticVfs& vfs, StrView logical_id);

enum class FontAtlasKind : u8 {
    ScalarCoverageR8 = 0,
    MsdfRgbLinear,
};

struct FontAtlasMeta {
    FontAtlasKind kind = FontAtlasKind::ScalarCoverageR8;
    Str atlas_path;
    u32 atlas_width = 0u;
    u32 atlas_height = 0u;
    u32 channels = 1u;
    bool linear_color = true;
    f32 px_range = 0.0f;
    f32 em_size = 0.0f;
};

[[nodiscard]] Expected<FontAtlasMeta, SemanticError> ParseFontAtlasMetaToml(StrView toml_text);
[[nodiscard]] Expected<FontAtlasMeta, SemanticError> LoadSemanticFontMeta(const SemanticVfs& vfs, StrView logical_id);

} // namespace core
