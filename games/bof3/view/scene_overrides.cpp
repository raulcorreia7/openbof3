#include <bof3/view/scene_projector.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/text.hpp>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace bof3::view {
namespace {

// The module's RGBA upload has no channel-layout tag. Expand only an authored XY
// normal on load. A zero blue channel in an XYZ map is meaningful.
void ExpandNormalZ(std::vector<::core::byte>& pixels) {
    constexpr f32 kMid = 127.5f;
    for (usize i = 0; i < pixels.size(); i += ::core::kRgbaChannels) {
        const f32 x = std::to_integer<u8>(pixels[i]) / kMid - 1.0f;
        const f32 y = std::to_integer<u8>(pixels[i + 1]) / kMid - 1.0f;
        const f32 z = std::sqrt(std::max(0.0f, 1.0f - x * x - y * y));
        pixels[i + 2] = static_cast<::core::byte>(std::lround((1.0f + z) * kMid));
    }
}

struct FieldMapLoader {
    const io::Mount& pack;
    const ::core::SemanticVfs& vfs;
    StrView prefix;
    AttachedAssetCache& assets;
    usize& remaining_bytes;

    [[nodiscard]] ::core::Expected<u64, Str> Load(StrView path, bool normal) const {
        constexpr usize kMaxMapBytes = 64u * ::core::kBytesPerMiB;
        constexpr u64 kNormalDomain = 0x4E4Du;
        constexpr u64 kMapDomain = 0x504Du;
        if (io::NormalizePath(path) != path) return std::unexpected(Str{"Invalid field map path"});
        const u64 id = AttachedAssetCache::Key(normal ? kNormalDomain : kMapDomain, prefix, ::core::Fnv1a64Str(path));
        if (assets.field_maps.contains(id)) return id;
        auto raw = io::ReadBoundedFromMount(pack, path, kMaxMapBytes);
        if (!raw) return std::unexpected("Cannot read field map " + Str{path});
        auto decoded = ::core::DecodeTextureBytes(*raw, path);
        if (!decoded) return std::unexpected("Cannot decode field map " + Str{path});
        if (decoded->rgba8.size() > remaining_bytes) return std::unexpected(Str{"Field maps exceed the pixel budget"});
        remaining_bytes -= decoded->rgba8.size();
        if (normal && decoded->source_rg) ExpandNormalZ(decoded->rgba8);
        auto& map = assets.field_maps[id];
        map.texture_id = id;
        map.revision = ::core::Fnv1a64(::core::ByteSpan{*raw});
        map.source = AssetDescriptorSource::MaterialPack;
        map.tim_bpp = 0u;
        map.width = decoded->width;
        map.height = decoded->height;
        map.shared_pixels = std::make_shared<const std::vector<::core::byte>>(std::move(decoded->rgba8));
        return id;
    }

    using Result = ::core::Expected<void, Str>;

    [[nodiscard]] Result Material(StrView id, FieldMeshMaterial& binding) const {
        auto mat = ::core::LoadSemanticMaterial(vfs, id);
        if (!mat || !mat->from_manifest) return std::unexpected("Invalid material " + Str{id});
        using M = ::core::MaterialAsset;
        using B = FieldMeshMaterial;
        constexpr std::array kSlots{
            std::pair{&M::albedo, &B::albedo_tex_id}, std::pair{&M::normal, &B::normal_tex_id},
            std::pair{&M::orm, &B::orm_tex_id},       std::pair{&M::emissive, &B::emissive_tex_id},
            std::pair{&M::height, &B::height_tex_id}, std::pair{&M::palette_lut, &B::palette_tex_id},
        };
        for (const auto& [source, target] : kSlots) {
            const auto& file = (*mat).*source;
            if (file.empty() || file == "UNSET") continue;
            if (file == "CLEAR" || file == "none") {
                binding.*target = 0;
                continue;
            }
            const Str path = file.starts_with("textures/") ? "assets/" + file : file;
            auto texture = Load(path, target == &B::normal_tex_id);
            if (!texture) return std::unexpected(texture.error());
            binding.*target = *texture;
        }
        return {};
    }

    [[nodiscard]] Result Sprite(StrView id) const {
        auto character = ::core::ParseIntegerExact<u32>(id);
        if (!character) return {};
        auto sprite = ::core::LoadSemanticSprite(vfs, id);
        if (!sprite || sprite->albedo.rgba8.size() > remaining_bytes)
            return std::unexpected("Invalid sprite " + Str{id});
        auto& image = sprite->albedo;
        remaining_bytes -= image.rgba8.size();
        auto& atlas = assets.sprites[*character];
        constexpr u64 kSpriteDomain = 0x5350u;
        atlas.texture_id = AttachedAssetCache::Key(kSpriteDomain, prefix, *character);
        atlas.revision = ::core::Fnv1a64(::core::ByteSpan{image.rgba8});
        atlas.source = AssetDescriptorSource::MaterialPack;
        atlas.tim_bpp = 0;
        atlas.width = image.width;
        atlas.height = image.height;
        atlas.shared_pixels = std::make_shared<const std::vector<::core::byte>>(std::move(image.rgba8));
        return {};
    }

    [[nodiscard]] Result Model(StrView id, FieldMeshMaterial& binding) const;
    [[nodiscard]] Result Read(StrView path) const;
};

using Result = FieldMapLoader::Result;
using ::core::byte;

[[nodiscard]] Opt<FieldMeshMaterial> Owner(StrView id) {
    if (id.starts_with("areas/")) id.remove_prefix(StrView{"areas/"}.size());
    const auto slash = id.find('/');
    if (slash == StrView::npos) return {};
    auto area = ::core::ParseIntegerExact<u32>(id.substr(0, slash));
    if (!area) return {};
    id.remove_prefix(slash + 1);
    if (id.starts_with("draw_")) id.remove_prefix(StrView{"draw_"}.size());
    const auto draw = id == "ground" ? GroundDrawId(*area) : ::core::ParseIntegerExact<u64>(id).value_or(0);
    if (!draw) return {};
    return FieldMeshMaterial{.area_id = *area, .draw_id = draw};
}

[[nodiscard]] Result AppendPrimitive(ProjectedMeshBuffers& dst, const ::core::StaticMeshAsset& src,
                                     const ::core::MeshPrimitive& part, const Mat4& world, usize& remaining) {
    constexpr usize kTriangle = 3;
    constexpr usize kVertexCost = sizeof(sdk::MeshVertex) + sizeof(PbrVertexTangent) + sizeof(u32);
    if (part.index_count > remaining / kVertexCost) return std::unexpected(Str{"Model exceeds geometry budget"});
    remaining -= part.index_count * kVertexCost;
    const auto transform = Mat3{world};
    const auto det = ::core::math::Det(transform);
    if (!std::isfinite(det) || det == 0) return std::unexpected(Str{"Singular model transform"});
    const auto normal = ::core::math::Transpose(::core::math::Inverse(transform));
    for (usize i = 0; i < part.index_count; ++i) {
        const auto& vertex = src.vertices[src.indices[part.first_index + i]];
        const Vec3 p = ::core::math::TransformPoint(world, vertex.position);
        const Vec3 n = ::core::math::SafeNormalize(normal * vertex.normal, {0, 1, 0});
        const auto c = vertex.color;
        const f32 shade = vertex.shade;
        // Apply the authored modulation once at the floating point draw boundary.
        dst.indices.push_back(static_cast<u32>(dst.vertices.size()));
        dst.vertices.push_back({{p.x, p.y, p.z},
                                {vertex.uv.x, vertex.uv.y},
                                {c.r * shade, c.g * shade, c.b * shade, c.a},
                                {n.x, n.y, n.z}});
        auto& tbn = dst.tangents.emplace_back();
        if (vertex.tangent.w != 0) {
            const auto t = ::core::math::SafeNormalize(transform * Vec3{vertex.tangent}, {1, 0, 0});
            const f32 sign = det < 0 ? -vertex.tangent.w : vertex.tangent.w;
            const auto b = sign * ::core::math::Cross(n, t);
            tbn.tangent_and_sign = {t.x, t.y, t.z, sign};
            tbn.bitangent = {b.x, b.y, b.z};
        } else if (i % kTriangle == kTriangle - 1) {
            const auto first = dst.vertices.size() - kTriangle;
            const auto* tri = dst.vertices.data() + first;
            for (usize j = 0; j < kTriangle; ++j)
                SceneProjector::ComputeOrthonormalTbn(tri[0].position, tri[1].position, tri[2].position, tri[0].uv,
                                                      tri[1].uv, tri[2].uv, tri[j].normal, dst.tangents[first + j]);
        }
    }
    return {};
}

[[nodiscard]] ::core::Expected<f32, Str> ModelScale(const io::Mount& pack, StrView id) {
    const Str sidecar = "assets/models/" + Str{id} + ".model.toml";
    auto text = io::ReadText(pack, sidecar, ::core::kBytesPerMiB);
    if (!text && text.error() != io::VfsError::NotFound) return std::unexpected("Cannot read " + sidecar);
    auto doc = ::core::toml::ParseText(text.value_or(""));
    if (!doc) return std::unexpected("Invalid " + sidecar);
    const auto scale = static_cast<f32>(doc->GetF64("scale").value_or(doc->find("scale") ? 0.0 : 1.0));
    if (!std::isfinite(scale) || scale <= 0) return std::unexpected("Invalid scale in " + sidecar);
    return scale;
}

Result AppendInstances(ProjectedMeshBuffers& geometry, const ::core::StaticMeshAsset& src, const Mat4& base,
                       usize& remaining_bytes) {
    for (const auto& part : src.primitives) {
        if (src.nodes.empty()) {
            if (auto result = AppendPrimitive(geometry, src, part, base, remaining_bytes); !result) return result;
        }
        for (const auto& node : src.nodes) {
            if (node.mesh != part.mesh) continue;
            if (auto result = AppendPrimitive(geometry, src, part, base * node.world, remaining_bytes); !result)
                return result;
        }
    }
    return {};
}

Result FieldMapLoader::Model(StrView id, FieldMeshMaterial& binding) const {
    auto src = ::core::LoadSemanticModel(vfs, id, "_BOF3_SHADE");
    if (!src) return std::unexpected("Invalid model " + Str{id});
    const auto scale = ModelScale(pack, id);
    if (!scale) return std::unexpected(scale.error());
    Mat4 base{1.0f};
    base[0][0] = base[1][1] = base[2][2] = *scale;
    auto geometry = std::make_shared<ProjectedMeshBuffers>();
    if (auto result = AppendInstances(*geometry, *src, base, remaining_bytes); !result) return result;
    if (geometry->vertices.empty()) return std::unexpected("No visible primitives in " + Str{id});
    auto mesh = std::make_shared<ProjectedAreaMesh>();
    mesh->aabb_min = mesh->aabb_max = geometry->vertices.front().position;
    for (const auto& vertex : geometry->vertices) {
        const auto& pos = vertex.position;
        auto& lo = mesh->aabb_min;
        auto& hi = mesh->aabb_max;
        lo = {std::min(lo.x, pos.x), std::min(lo.y, pos.y), std::min(lo.z, pos.z)};
        hi = {std::max(hi.x, pos.x), std::max(hi.y, pos.y), std::max(hi.z, pos.z)};
    }
    mesh->vertex_count = geometry->vertices.size();
    mesh->index_count = geometry->indices.size();
    mesh->fixed_geometry = std::move(geometry);
    binding.model = std::move(mesh);
    return {};
}

Result FieldMapLoader::Read(StrView path) const {
    const auto stem = [&](StrView folder, StrView suffix) -> StrView {
        if (!path.starts_with(folder) || !path.ends_with(suffix) || path.size() <= folder.size() + suffix.size())
            return {};
        return path.substr(folder.size(), path.size() - folder.size() - suffix.size());
    };
    for (StrView ext : {".ktx2", ".webp", ".png"}) {
        const auto sprite = stem("assets/sprites/", ext);
        if (!sprite.empty()) return Sprite(sprite);
    }
    const auto material = stem("assets/materials/", ".mat.toml");
    const auto model = stem("assets/models/", ".glb");
    const auto owner = Owner(material.empty() ? model : material);
    if (!owner) return {};
    auto& binding = assets.field_materials[owner->area_id].try_emplace(owner->draw_id, *owner).first->second;
    return material.empty() ? Model(model, binding) : Material(material, binding);
}

Result PackPixels(std::vector<byte>& pixels, ::core::ByteSpan lut, bool height, bool flat) {
    constexpr usize kChannels = ::core::kRgbaChannels;
    constexpr std::array kFlat{byte{128}, byte{128}, byte{255}};
    for (usize i = 0; i < pixels.size(); i += kChannels) {
        if (height) {
            if (flat) std::ranges::copy(kFlat, pixels.data() + i);
            pixels[i + kChannels - 1] = lut[i];
        } else {
            const usize offset = std::to_integer<u8>(pixels[i]) * kChannels;
            if (offset + kChannels > lut.size()) return std::unexpected(Str{"Palette index out of bounds"});
            std::copy_n(lut.data() + offset, kChannels, pixels.data() + i);
        }
    }
    return {};
}

// The draw ABI samples height from normal alpha and accepts resolved RGBA albedo.
// Compose once after layering so a higher layer can replace either input alone.
Result BakeChannels(AttachedAssetCache& assets, u64& base, u64 detail, bool height, usize& remaining) {
    if (!detail) return {};
    if (!height && !base) return std::unexpected(Str{"Palette LUT requires indexed albedo"});
    const auto& aux = assets.field_maps.at(detail);
    const auto& image = base ? assets.field_maps.at(base) : aux;
    if (height && (image.width != aux.width || image.height != aux.height))
        return std::unexpected(Str{"Height and normal dimensions differ"});
    const u64 id = AttachedAssetCache::Key(base, height ? "height" : "palette", detail);
    if (!assets.field_maps.contains(id)) {
        auto src = image.Pixels();
        auto lut = aux.Pixels();
        if (src.size() > remaining) return std::unexpected(Str{"Composite exceeds pixel budget"});
        remaining -= src.size();
        auto pixels = std::make_shared<std::vector<byte>>(src.begin(), src.end());
        if (auto result = PackPixels(*pixels, lut, height, !base); !result) return result;
        auto map = image;
        map.revision = ::core::Fnv1a64(::core::ByteSpan{*pixels});
        map.texture_id = id;
        map.shared_pixels = std::move(pixels);
        assets.field_maps.emplace(id, std::move(map));
    }
    base = id;
    return {};
}
} // namespace

::core::Expected<void, Str> SceneProjector::AttachFieldPacks(const sdk::HostServiceTable* services,
                                                             Span<const Str> entries) {
    constexpr usize kFieldMapBudget = 256u * ::core::kBytesPerMiB;
    usize remaining = kFieldMapBudget;
    auto overrides = visuals::LoadPresentation(services, entries, [&](const visuals::AssetLayer& layer, StrView path) {
        return FieldMapLoader{layer.pack, layer.vfs, layer.prefix, m_attached, remaining}.Read(path);
    });
    if (!overrides) return std::unexpected(overrides.error());
    m_attached.presentation = std::move(*overrides);
    for (auto& area : m_attached.field_materials) {
        for (auto& [draw, b] : area.second) {
            if (auto r = BakeChannels(m_attached, b.normal_tex_id, b.height_tex_id, true, remaining); !r) return r;
            if (auto r = BakeChannels(m_attached, b.albedo_tex_id, b.palette_tex_id, false, remaining); !r) return r;
        }
    }
    return {};
}
} // namespace bof3::view
