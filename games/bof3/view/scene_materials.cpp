#include <bof3/sim/battle/battle_types.hpp>
#include <bof3/sim/rules/progression_rules.hpp>
#include <bof3/view/scene_projector.hpp>
#include <bof3/view/spell_visuals.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/math.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/sim/module/host_vfs_bridge.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace bof3::view {
namespace {

struct ChrysmFinish {
    sdk::ColorRGBA pigment;
    f32 roughness;
    f32 sheen;
    f32 emission;
};
constexpr ChrysmFinish kShard{{0.62f, 0.25f, 0.90f, 1.0f}, 0.16f, 0.72f, 0.18f};
constexpr ChrysmFinish kVein{{0.58f, 0.22f, 0.88f, 1.0f}, 0.12f, 0.88f, 0.26f};
constexpr f32 kChrysmIor = 1.54f;
constexpr f32 kChrysmReactivity = 0.35f;
constexpr f32 kMatteRoughness = 0.80f;
constexpr f32 kMatteIor = 1.50f;
constexpr f32 kGeneRoughness = 0.18f;
constexpr f32 kGeneMetalness = 0.05f;
constexpr f32 kGeneSheen = 0.35f;
constexpr f32 kGeneIor = 1.62f;

// Canonical sRGB hues for all 18 Dragon Genes (vivid elemental/mystic palette, never pure white).
inline constexpr std::array<sdk::ColorRGBA, sim_rules::kDragonGeneCount> kDragonGeneHues{{
    {0.94f, 0.34f, 0.14f, 1.0f}, // 0: Flame
    {0.22f, 0.72f, 0.96f, 1.0f}, // 1: Frost
    {0.96f, 0.80f, 0.18f, 1.0f}, // 2: Thunder
    {0.42f, 0.24f, 0.78f, 1.0f}, // 3: Shadow
    {0.95f, 0.86f, 0.44f, 1.0f}, // 4: Radiance
    {0.24f, 0.80f, 0.46f, 1.0f}, // 5: Force
    {0.26f, 0.50f, 0.90f, 1.0f}, // 6: Defender
    {0.82f, 0.26f, 0.74f, 1.0f}, // 7: Eldritch
    {0.34f, 0.90f, 0.82f, 1.0f}, // 8: Miracle
    {0.68f, 0.48f, 0.24f, 1.0f}, // 9: Gross
    {0.58f, 0.78f, 0.24f, 1.0f}, // 10: Thorn
    {0.76f, 0.32f, 0.56f, 1.0f}, // 11: Reverse
    {0.72f, 0.28f, 0.86f, 1.0f}, // 12: Mutant
    {0.48f, 0.62f, 0.88f, 1.0f}, // 13: Unknown
    {0.88f, 0.48f, 0.78f, 1.0f}, // 14: Trance
    {0.56f, 0.42f, 0.48f, 1.0f}, // 15: Failure
    {0.30f, 0.84f, 0.68f, 1.0f}, // 16: Fusion
    {0.64f, 0.42f, 0.96f, 1.0f}, // 17: Infinity
}};

struct SpellAnchor {
    Vec3 world;
    sdk::Float3 screen;
};

// The impact can outlive a slain actor's billboard. Require its last visible pose from this encounter.
[[nodiscard]] Opt<Vec3> LastVisibleCenter(const SceneProjectionInput& input, const ProjectedSceneFrame& out,
                                          const ActorVisualSnapshot& fallen, const auto& center) {
    const auto* previous = input.prev_snapshot;
    const auto& current = *input.curr_snapshot;
    if (!previous || previous->cut_epoch != current.cut_epoch || previous->tick + 1u != current.tick ||
        previous->area_id != current.area_id)
        return {};
    const auto& actors = current.spells.prior_actors.empty() ? previous->actors : current.spells.prior_actors;
    const auto actor = std::ranges::find(actors, fallen.entity_id, &ActorVisualSnapshot::entity_id);
    if (actor == actors.end() || !actor->visible || actor->slot != fallen.slot ||
        actor->character_id != fallen.character_id || actor->area_id != fallen.area_id || actor->role != fallen.role)
        return {};
    return center(*actor, out.arena ? out.arena->Place(actor->position, actor->slot) : actor->position);
}

[[nodiscard]] Opt<Vec3> BattleOwnerCenter(const SceneProjectionInput& input, const ProjectedSceneFrame& out, u32 slot,
                                          const auto& center) {
    const auto* owner = input.battle->FindCombatant(slot);
    if (!owner || !owner->active || owner->escaped) return {};
    const auto& actors = input.curr_snapshot->actors;
    const auto actor = std::ranges::find(actors, slot, &ActorVisualSnapshot::slot);
    if (actor == actors.end() || !actor->entity_id || actor->character_id != owner->character_id ||
        actor->area_id != input.curr_snapshot->area_id ||
        (input.battle->area_id && actor->area_id != input.battle->area_id))
        return {};
    if (actor->visible != owner->IsAlive()) return {};
    if (!actor->visible) return LastVisibleCenter(input, out, *actor, center);
    const auto bb = std::ranges::find(out.billboard_actors, actor->entity_id, &ProjectedBillboardActor::entity_id);
    if (bb == out.billboard_actors.end() || !bb->sprite_count) return {};
    return center(*actor, bb->position);
}

void EmitSpellImpact(ProjectedSceneFrame& out, const SpellImpact& hit, f32 focal_y, const auto& anchor) {
    if (hit.ability_id >= visuals::kSpellVisualRecipes.size()) return;
    const auto& recipe = visuals::kSpellVisualRecipes[hit.ability_id];
    if (recipe.motif_id == visuals::kReservedSpellMotif) return;
    const auto caster = anchor(hit.caster_slot);
    const auto target = anchor(hit.target_slot);
    if (!caster || !target) return;
    out.vfx_cues.push_back(visuals::MakeSpellCue(recipe, target->screen, caster->screen));
    if (!recipe.EmitsLight()) return;
    const f32 radius = recipe.radius_vh * 2.0f * target->screen.z / focal_y;
    const u32 flags = sdk::kLightFlagWorldSpace | (recipe.casts_shadow ? sdk::kLightFlagCastsShadow : 0u);
    out.local_lights.push_back({
        target->world.x,
        target->world.y,
        target->world.z,
        radius,
        recipe.color.r,
        recipe.color.g,
        recipe.color.b,
        recipe.intensity,
        sdk::kLightPrioritySecondaryAccent,
        flags,
    });
}

} // namespace

sdk::Float3 SceneProjector::SrgbToLinear(sdk::ColorRGBA srgb) noexcept {
    return {::core::SrgbToLinear(srgb.r), ::core::SrgbToLinear(srgb.g), ::core::SrgbToLinear(srgb.b)};
}

// Only energy changes. Both mounted and explicitly supplied props retain their pigment.
f32 ChrysmPulse(f64 time) noexcept {
    constexpr f32 kPulseDepth = 0.08f;
    constexpr f64 kPulseHz = 0.30;
    return 1.0f + kPulseDepth * static_cast<f32>(std::sin(2.0 * std::numbers::pi * kPulseHz * time));
}

f32 PropLightRadius(f32 half_width) noexcept {
    constexpr f32 kLightRadiusScale = 5.0f;
    constexpr f32 kMinRadius = 1.5f;
    return std::max(half_width * kLightRadiusScale, kMinRadius);
}

void ProjectedSceneFrame::AppendPropLight(const SurfaceMaterialSpec& mat, sdk::Float3 center, f32 half_width) {
    constexpr f32 kLightGain = 0.85f;
    constexpr f32 kPeakIntensity = 0.45f;
    constexpr f32 kMinEmission = 1e-4f;
    if (!environment.hd_lighting || mat.emissive_intensity <= kMinEmission) return;
    local_lights.push_back({
        .x = center.x,
        .y = center.y,
        .z = center.z,
        .radius = PropLightRadius(half_width),
        .r = mat.emissive_rgb.x,
        .g = mat.emissive_rgb.y,
        .b = mat.emissive_rgb.z,
        .intensity = std::min(mat.emissive_intensity * kLightGain, kPeakIntensity),
        .priority = sdk::kLightPrioritySecondaryAccent,
        .flags = sdk::kLightFlagWorldSpace,
    });
}

SurfaceMaterialSpec SceneProjector::BuildChrysmMaterial(bool broken_shard, const EnhancementPolicy& policy) noexcept {
    SurfaceMaterialSpec mat{};
    mat.kind = SurfaceMaterialKind::ChrysmCrystal;
    const auto& chrysm = broken_shard ? kShard : kVein;
    mat.srgb_albedo = chrysm.pigment;
    mat.linear_albedo = SrgbToLinear(mat.srgb_albedo);
    mat.ao = 1.0f;
    mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);
    if (policy.pbr_materials && !policy.IsVanilla()) {
        const f32 peak = std::max({mat.linear_albedo.x, mat.linear_albedo.y, mat.linear_albedo.z, 1e-4f});
        mat.roughness = chrysm.roughness;
        mat.fresnel_sheen = chrysm.sheen;
        mat.ior = kChrysmIor;
        mat.emissive_rgb = {mat.linear_albedo.x / peak, mat.linear_albedo.y / peak, mat.linear_albedo.z / peak};
        mat.emissive_intensity = chrysm.emission;
        mat.reactivity = kChrysmReactivity;
        mat.draw_meta_flags = sdk::kDrawMetaFlagOccluder;
    } else {
        mat.roughness = kMatteRoughness;
        mat.ior = kMatteIor;
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    }
    return mat;
}

SurfaceMaterialSpec SceneProjector::BuildDragonGeneMaterial(u8 gene_id, f32 reactivity,
                                                            const EnhancementPolicy& policy) noexcept {
    SurfaceMaterialSpec mat{};
    mat.kind = SurfaceMaterialKind::DragonGene;
    const usize idx = static_cast<usize>(gene_id) % kDragonGeneHues.size();
    mat.srgb_albedo = kDragonGeneHues[idx];
    mat.linear_albedo = SrgbToLinear(mat.srgb_albedo);
    mat.ao = 1.0f;
    mat.render_class = static_cast<u8>(sdk::RenderClass::RaisedProp);

    if (policy.pbr_materials && !policy.IsVanilla()) {
        const f32 react = std::clamp(reactivity, 0.0f, 1.0f);
        const f32 peak = std::max({mat.linear_albedo.x, mat.linear_albedo.y, mat.linear_albedo.z, 1e-4f});
        mat.roughness = kGeneRoughness;
        mat.metalness = kGeneMetalness;
        mat.fresnel_sheen = kGeneSheen;
        mat.ior = kGeneIor;
        mat.reactivity = react;
        mat.emissive_intensity = react * kDefaultMaxDragonGeneEmissive;
        mat.emissive_rgb = {mat.linear_albedo.x / peak, mat.linear_albedo.y / peak, mat.linear_albedo.z / peak};
        mat.draw_meta_flags = sdk::kDrawMetaFlagOccluder;
    } else {
        mat.roughness = kMatteRoughness;
        mat.metalness = 0.0f;
        mat.fresnel_sheen = 0.0f;
        mat.ior = kMatteIor;
        mat.reactivity = 0.0f;
        mat.emissive_rgb = {0.0f, 0.0f, 0.0f};
        mat.emissive_intensity = 0.0f;
        mat.draw_meta_flags = sdk::kDrawMetaFlagNoBloom;
    }
    return mat;
}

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

    [[nodiscard]] ::core::Expected<FieldMeshMaterial, Str> Read(const ::core::json::Value& row) const {
        const auto number = [&](StrView key) {
            const auto* field = row.find(key);
            return field ? field->AsU64() : std::nullopt;
        };
        const auto area = number("area");
        const auto draw = number("draw_id");
        if (!area || *area > std::numeric_limits<u32>::max() || !draw.value_or(0u))
            return std::unexpected(Str{"Expected an area and nonzero draw_id"});
        FieldMeshMaterial binding{.area_id = static_cast<u32>(*area), .draw_id = *draw};
        constexpr std::array kSlots{
            std::pair{"normal_map", &FieldMeshMaterial::normal_tex_id},
            std::pair{"orm_map", &FieldMeshMaterial::orm_tex_id},
            std::pair{"emissive_map", &FieldMeshMaterial::emissive_tex_id},
        };
        for (const auto& [key, member] : kSlots) {
            const auto* file = row.find(key);
            if (!file) continue;
            auto id = Load(file->AsString().value_or(""), member == &FieldMeshMaterial::normal_tex_id);
            if (!id) return std::unexpected(id.error());
            binding.*member = *id;
        }
        if (!binding.normal_tex_id && !binding.orm_tex_id && !binding.emissive_tex_id)
            return std::unexpected(Str{"Field material has no texture maps"});
        return binding;
    }
};

} // namespace

::core::Expected<void, Str> SceneProjector::AttachFieldPacks(const sdk::HostServiceTable* services,
                                                             Span<const Str> entries) {
    constexpr StrView kManifest = "materials/field.json";
    constexpr usize kFieldMapBudget = 256u * ::core::kBytesPerMiB;
    usize remaining_bytes = kFieldMapBudget;
    usize remaining_text = ::core::kBytesPerMiB;
    for (const auto& prefix : entries) {
        auto pack = sim::OpenScriptPack(services, prefix);
        if (!pack) return std::unexpected("Cannot open field pack " + prefix);
        auto text = io::ReadText(*pack, kManifest, ::core::kBytesPerMiB);
        if (!text && text.error() == io::VfsError::NotFound) continue;
        if (!text || text->size() > remaining_text) return std::unexpected("Cannot read field materials in " + prefix);
        remaining_text -= text->size();
        auto rows = ::core::json::ParseText(*text);
        if (!rows || !rows->IsArray()) return std::unexpected("Expected a field material array in " + prefix);
        const FieldMapLoader loader{*pack, prefix, m_attached, remaining_bytes};
        for (const auto& row : *rows->AsArray()) {
            auto binding = loader.Read(row);
            if (!binding) return std::unexpected(prefix + ": " + binding.error());
            if (!AttachFieldMaterial(*binding)) return std::unexpected("Invalid field material in " + prefix);
        }
    }
    return {};
}

bool SceneProjector::AttachFieldMaterial(const FieldMeshMaterial& material) {
    if (!material.draw_id) return false;
    if (material.light) {
        const auto& l = *material.light;
        const std::array values{l.x, l.y, l.z, l.r, l.g, l.b, l.intensity, l.radius};
        if (!std::ranges::all_of(values, [](f32 v) { return std::isfinite(v); }) || l.intensity <= 0 || l.radius <= 0 ||
            std::min({l.r, l.g, l.b}) < 0 || std::max({l.r, l.g, l.b}) <= 0)
            return false;
    }
    m_attached.field_materials[material.area_id].insert_or_assign(material.draw_id, material);
    return true;
}

void SceneProjector::ApplyFieldMaterials(const EnhancementPolicy& policy, ProjectedSceneFrame& out) const {
    if (!policy.pbr_materials) return;
    const auto area = m_attached.field_materials.find(out.area_id);
    if (area == m_attached.field_materials.end()) return;
    for (auto& mesh : out.area_meshes) {
        const auto found = area->second.find(mesh.draw_id);
        if (found == area->second.end()) continue;
        if (std::ranges::count(out.area_meshes, mesh.draw_id, &ProjectedAreaMesh::draw_id) != 1) continue;
        const auto& binding = found->second;
        auto& mat = mesh.material;
        if (binding.normal_tex_id) mat.normal_tex_id = binding.normal_tex_id;
        mat.orm_tex_id = binding.orm_tex_id;
        mat.emissive_tex_id = binding.emissive_tex_id;
        for (const u64 id : {binding.normal_tex_id, binding.orm_tex_id, binding.emissive_tex_id}) {
            if (!id || std::ranges::contains(out.textures, id, &ProjectedTextureAtlas::texture_id)) continue;
            if (const auto it = m_attached.field_maps.find(id); it != m_attached.field_maps.end())
                out.textures.push_back(it->second);
        }
        if (!binding.light || !policy.hd_lighting || mesh.asset_source != AssetDescriptorSource::RetailTmdBinary)
            continue;
        auto light = *binding.light;
        light.x += std::midpoint(mesh.aabb_min.x, mesh.aabb_max.x);
        light.y += std::midpoint(mesh.aabb_min.y, mesh.aabb_max.y);
        light.z += std::midpoint(mesh.aabb_min.z, mesh.aabb_max.z);
        light.flags = sdk::kLightFlagWorldSpace | (light.flags & sdk::kLightFlagCastsShadow);
        out.local_lights.push_back(light);
    }
}

void SceneProjector::EmitBattleImpacts(const SceneProjectionInput& input, sdk::Float3 camera,
                                       ProjectedSceneFrame& out) const {
    const auto* snapshot = input.curr_snapshot;
    if (!out.environment.hd_lighting || !input.battle || !snapshot || snapshot->spells.hits.empty()) return;

    // Match the orbital camera and aspect extension used for world billboards. Their pivot is the foot.
    const Vec3 eye{camera.x, camera.y, camera.z};
    const auto target_point = out.camera.target;
    const Vec3 forward =
        ::core::math::SafeNormalize(Vec3{target_point.x, target_point.y, target_point.z} - eye, {0, 0, -1});
    const Vec3 right = ::core::math::SafeNormalize(::core::math::Cross(forward, {0, 1, 0}), {1, 0, 0});
    const Vec3 up = ::core::math::Cross(right, forward);
    const f32 aspect = static_cast<f32>(out.viewport_width) / static_cast<f32>(out.viewport_height);
    constexpr f32 kReferenceAspect = static_cast<f32>(sim_field::kCameraClassicWidth) / sim_field::kCameraVirtualHeight;
    const f32 focal_y = std::max(out.camera.focal_length * std::min(aspect / kReferenceAspect, 1.0f),
                                 1.0f / std::tan(std::numbers::pi_v<f32> / 3.0f));
    // A fatal hit has no current billboard. Resolve both poses against the same canvas and pivot.
    const auto actor_center = [&](const ActorVisualSnapshot& actor, sdk::Float3 pos) {
        const Vec3 origin{pos.x, pos.y, pos.z};
        const auto* clip = m_attached.BattlePose(actor, {input, out.arena ? &*out.arena : nullptr});
        if (!clip) return origin + up * actor.half_height;
        const auto& frame = clip->animation.frames.front();
        const bool party = actor.role == VisualActorRole::PartyMember;
        const f32 facing = party == (out.arena && out.arena->party_on_right) ? -1.0f : 1.0f;
        const f32 dx = 0.5f * static_cast<f32>(frame.width) - static_cast<f32>(clip->origin_x);
        const f32 dy = static_cast<f32>(clip->origin_y) - 0.5f * static_cast<f32>(frame.height);
        return origin + right * (dx * facing * kSpriteTexelSize * actor.pose_scale.x) +
               up * (dy * kSpriteTexelSize * actor.pose_scale.y);
    };
    const auto anchor = [&](u32 slot) -> Opt<SpellAnchor> {
        const auto center = BattleOwnerCenter(input, out, slot, actor_center);
        if (!center) return {};
        const Vec3 offset = *center - eye;
        const f32 z = ::core::math::Dot(offset, forward);
        const bool in_depth_range = z >= out.camera.near_plane && z <= out.camera.far_plane;
        if (!in_depth_range) return {};
        const f32 scale = 0.5f * focal_y / z;
        return SpellAnchor{*center,
                           {0.5f + ::core::math::Dot(offset, right) * scale / aspect,
                            0.5f - ::core::math::Dot(offset, up) * scale, z}};
    };

    const auto first = out.vfx_cues.size();
    for (const auto& hit : snapshot->spells.hits) EmitSpellImpact(out, hit, focal_y, anchor);
    const auto age = snapshot->tick - snapshot->spells.start_tick;
    const auto sample_tick = static_cast<u32>(snapshot->tick - age % visuals::kSpellSampleTicks);
    const auto sample = (sample_tick << ENGINE_VFX_CUE_SAMPLE_SHIFT) & ENGINE_VFX_CUE_SAMPLE_MASK;
    for (auto& cue : ::core::MutSpan{out.vfx_cues}.subspan(first)) cue.flags |= ENGINE_VFX_CUE_FLAG_SAMPLED | sample;
}

} // namespace bof3::view
