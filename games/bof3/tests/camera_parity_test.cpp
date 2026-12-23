#include "area/area_presenter.hpp"
#include "camera/camera.hpp"
#include "camera/orbit_camera.hpp"
#include "party/party_field.hpp"

#include <array>
#include <cmath>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace bof3;

constexpr f32 kAspect4By3 = 4.0f / 3.0f;
constexpr f32 kProjectionEpsilon = 1e-5f;
constexpr f32 kMoveDeltaEpsilon = 1e-5f;
constexpr f32 kRadPerDeg = math::kPi / 180.0f;
constexpr std::array<i32, 4> kQuarterYawAnglesDeg{{45, 135, 225, 315}};

struct ScreenProjection {
    f32 x = 0.0f;
    f32 y = 0.0f;
    f32 depth = 0.0f;
    bool visible = false;
};

// Mirrors world_scene.cpp BuildCameraBasis + ProjectWorldPoint at 4:3 aspect.
[[nodiscard]] ScreenProjection ProjectOrbit4By3(const openbof::CameraView& cam, Vec3 world_pos) noexcept {
    const f32 cp = std::cos(cam.angles.x);
    const f32 sp = std::sin(cam.angles.x);
    const f32 cy = std::cos(cam.angles.z);
    const f32 sy = std::sin(cam.angles.z);
    const Vec3 eye_offset{cam.distance * cp * sy, cam.distance * (-sp), cam.distance * cp * cy};
    const f32 len = std::sqrt(eye_offset.x * eye_offset.x + eye_offset.y * eye_offset.y + eye_offset.z * eye_offset.z);
    const Vec3 forward{-eye_offset.x / len, -eye_offset.y / len, -eye_offset.z / len};
    constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
    const Vec3 r{forward.y * kWorldUp.z - forward.z * kWorldUp.y, forward.z * kWorldUp.x - forward.x * kWorldUp.z,
                 forward.x * kWorldUp.y - forward.y * kWorldUp.x};
    const f32 rlen = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    const Vec3 right = rlen > kProjectionEpsilon ? Vec3{r.x / rlen, r.y / rlen, r.z / rlen} : Vec3{cy, 0.0f, -sy};
    const Vec3 up{right.y * forward.z - right.z * forward.y, right.z * forward.x - right.x * forward.z,
                  right.x * forward.y - right.y * forward.x};

    const Vec3 eye{cam.target.x - forward.x * cam.distance, cam.target.y - forward.y * cam.distance,
                   cam.target.z - forward.z * cam.distance};
    const Vec3 d{world_pos.x - eye.x, world_pos.y - eye.y, world_pos.z - eye.z};
    const f32 cx = d.x * right.x + d.y * right.y + d.z * right.z;
    const f32 cy_up = d.x * up.x + d.y * up.y + d.z * up.z;
    const f32 cz = d.x * forward.x + d.y * forward.y + d.z * forward.z;
    if (cz < cam.near_plane || cz > cam.far_plane) return {};

    const f32 focal_y = cam.focal_length;
    const f32 focal_x = cam.focal_length / kAspect4By3;
    return {
        0.5f + 0.5f * (cx / cz) * focal_x,
        0.5f - 0.5f * (cy_up / cz) * focal_y,
        std::clamp((cz - cam.near_plane) / (cam.far_plane - cam.near_plane), 0.0f, 1.0f),
        true,
    };
}

[[nodiscard]] FieldCamera MakeRetailFieldCamera(i32 yaw_deg, Vec3 target) noexcept {
    FieldCamera fc{};
    fc.target = target;
    fc.angles_rad = {kDefaultFieldCameraPitchRad, 0.0f, static_cast<f32>(yaw_deg) * kRadPerDeg};
    fc.base_z = kDefaultFieldCameraBaseZ;
    fc.geom_screen = kDefaultFieldCameraGeomScreen;
    fc.near_z = kDefaultFieldCameraNearZ;
    fc.far_z = kDefaultFieldCameraFarZ;
    fc.RebuildBasis();
    return fc;
}

struct SpriteCaptureHost {
    std::vector<openbof::SpriteDraw> sprites{};

    static bool UploadTexture(void*, const openbof::TextureUpload*) { return true; }
    static bool SetCamera(void*, const openbof::CameraView*) { return true; }
    static bool SetEnvironment(void*, const openbof::SceneEnvironment*) { return true; }
    static bool DrawMeshes(void*, const openbof::MeshDraw*, usize) { return true; }
    static bool DrawSprites(void* host, const openbof::SpriteDraw* ptr, usize count) {
        auto* self = static_cast<SpriteCaptureHost*>(host);
        self->sprites.assign(ptr, ptr + count);
        return true;
    }

    openbof::RenderServiceTable table{
        openbof::kContractABIVersion,      static_cast<u32>(sizeof(openbof::RenderServiceTable)),
        &SpriteCaptureHost::UploadTexture, nullptr,
        &SpriteCaptureHost::SetCamera,     &SpriteCaptureHost::SetEnvironment,
        &SpriteCaptureHost::DrawMeshes,    &SpriteCaptureHost::DrawSprites,
    };

    openbof::HostServiceTable MakeServices() noexcept {
        openbof::HostServiceTable svc{};
        svc.abi_version = openbof::kContractABIVersion;
        svc.struct_size = static_cast<u32>(sizeof(openbof::HostServiceTable));
        svc.capability_flags = openbof::kServiceCapRender;
        svc.host = this;
        svc.render = &table;
        return svc;
    }
};

} // namespace

TEST_CASE("OrbitCamera Standard matches retail FieldCamera projection within 1e-5 across all 4 yaw steps") {
    const ViewportCanvas canvas = MakeViewportCanvas(kAspect4By3);
    constexpr Vec3 kTarget{12.5f, 1.25f, 8.75f};
    constexpr std::array<Vec3, 6> kSamplePoints{{
        {12.5f, 1.25f, 8.75f},
        {15.5f, 1.25f, 8.75f},
        {9.0f, 3.0f, 11.25f},
        {16.25f, -0.5f, 4.5f},
        {6.75f, 2.5f, 14.0f},
        {18.0f, 0.25f, 13.5f},
    }};

    for (const i32 yaw_deg : kQuarterYawAnglesDeg) {
        OrbitCamera orbit{};
        orbit.SetPreset(CameraPreset::Standard, true);
        orbit.Reset(yaw_deg, kTarget);
        const openbof::CameraView view = orbit.ToCameraView(false);
        const FieldCamera retail = MakeRetailFieldCamera(yaw_deg, kTarget);

        for (const Vec3 pt : kSamplePoints) {
            const ProjectedPoint expected = retail.Project(pt, canvas);
            const ScreenProjection actual = ProjectOrbit4By3(view, pt);
            REQUIRE(expected.visible);
            REQUIRE(actual.visible);
            CHECK(std::abs(actual.x - expected.screen.x) <= kProjectionEpsilon);
            CHECK(std::abs(actual.y - expected.screen.y) <= kProjectionEpsilon);
            CHECK(std::abs(actual.depth - expected.depth) <= kProjectionEpsilon);
        }
    }
}

TEST_CASE("Camera-relative movement aligns purely with screen right, left, up, and down across all 4 yaw steps") {
    constexpr Vec3 kOrigin{10.0f, 0.0f, 10.0f};
    struct MoveCase {
        f32 sx;
        f32 sy;
        f32 expected_sign_x;
        f32 expected_sign_y;
    };
    constexpr std::array<MoveCase, 4> kMoves{{
        {1.0f, 0.0f, 1.0f, 0.0f},
        {-1.0f, 0.0f, -1.0f, 0.0f},
        {0.0f, -1.0f, 0.0f, -1.0f},
        {0.0f, 1.0f, 0.0f, 1.0f},
    }};

    for (const i32 yaw_deg : kQuarterYawAnglesDeg) {
        OrbitCamera orbit{};
        orbit.Reset(yaw_deg, kOrigin);
        const openbof::CameraView view = orbit.ToCameraView(false);
        const CameraBasis basis = orbit.Basis();
        const ScreenProjection p0 = ProjectOrbit4By3(view, kOrigin);
        REQUIRE(p0.visible);

        for (const MoveCase& mc : kMoves) {
            const Vec2 delta_xz{
                basis.right.x * mc.sx - basis.forward.x * mc.sy,
                basis.right.y * mc.sx - basis.forward.y * mc.sy,
            };
            const ScreenProjection p1 =
                ProjectOrbit4By3(view, {kOrigin.x + delta_xz.x, kOrigin.y, kOrigin.z + delta_xz.y});
            REQUIRE(p1.visible);
            const f32 dx = p1.x - p0.x;
            const f32 dy = p1.y - p0.y;
            if (mc.expected_sign_x != 0.0f) {
                CHECK(dx * mc.expected_sign_x > 0.0f);
                CHECK(std::abs(dy) <= kMoveDeltaEpsilon);
            } else {
                CHECK(dy * mc.expected_sign_y > 0.0f);
                CHECK(std::abs(dx) <= kMoveDeltaEpsilon);
            }
        }
    }
}

TEST_CASE("AreaPresenter mirrors character billboards relative to camera right across yaw rotations") {
    sim::SimWorld world;
    auto& reg = world.Registry();

    const entt::entity npc = reg.create();
    reg.emplace<Transform3D>(npc, Transform3D{{4.0f, 0.0f, 4.0f}});
    reg.emplace<NpcTag>(npc);
    reg.emplace<Facing>(npc, Facing{3u, false}); // Facing world +X.
    reg.emplace<BillboardSprite>(npc, BillboardSprite{1u, {1.0f, 1.5f}, {0.5f, 1.0f}});

    const entt::entity prop = reg.create();
    reg.emplace<Transform3D>(prop, Transform3D{{5.0f, 0.0f, 4.0f}});
    reg.emplace<PropTag>(prop);
    reg.emplace<Facing>(prop, Facing{3u, false});
    reg.emplace<BillboardSprite>(prop, BillboardSprite{2u, {1.0f, 1.0f}, {0.5f, 1.0f}});

    FieldMap area{};
    area.width = 8u;
    area.height = 8u;
    const FieldStory story{};
    AreaPresenter presenter;
    SpriteCaptureHost host;
    const openbof::HostServiceTable svc = host.MakeServices();

    const auto find_mirror = [&](u64 tex_id) -> bool {
        for (const auto& sp : host.sprites) {
            if (sp.texture_id == tex_id) return sp.mirror;
        }
        return false;
    };

    OrbitCamera cam{};
    cam.Reset(45, {4.0f, 0.0f, 4.0f});
    (void)presenter.Present(&svc, world, nullptr, area, 0u, cam, story);
    CHECK(find_mirror(1u));
    CHECK_FALSE(find_mirror(2u));

    cam.Reset(135, {4.0f, 0.0f, 4.0f});
    (void)presenter.Present(&svc, world, nullptr, area, 0u, cam, story);
    CHECK_FALSE(find_mirror(1u));
    CHECK_FALSE(find_mirror(2u));

    cam.Reset(225, {4.0f, 0.0f, 4.0f});
    (void)presenter.Present(&svc, world, nullptr, area, 0u, cam, story);
    CHECK_FALSE(find_mirror(1u));
    CHECK_FALSE(find_mirror(2u));

    cam.Reset(315, {4.0f, 0.0f, 4.0f});
    (void)presenter.Present(&svc, world, nullptr, area, 0u, cam, story);
    CHECK(find_mirror(1u));
    CHECK_FALSE(find_mirror(2u));
}
