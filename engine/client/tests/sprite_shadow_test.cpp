#include <engine/client/sprite_shadow.hpp>

#include <doctest/doctest.h>

namespace {

using namespace client;

} // namespace

TEST_CASE("sprite_shadow computes grounded contact blob and attenuates with height") {
    SpriteShadowCasterDesc grounded{};
    grounded.foot_world_pos = {2.0f, 0.0f, 3.0f};
    grounded.ground_y = 0.0f;
    grounded.sprite_width = 1.0f;
    grounded.sprite_height = 2.0f;

    const ContactBlobShadowDesc on_ground = ComputeContactBlobShadow(grounded);
    REQUIRE(on_ground.visible);
    CHECK(on_ground.center.y == doctest::Approx(kDefaultGroundBiasY));
    CHECK(on_ground.opacity == doctest::Approx(kDefaultShadowBaseOpacity));
    CHECK(on_ground.radius_x > on_ground.radius_z);

    SpriteShadowCasterDesc airborne = grounded;
    airborne.foot_world_pos.y = 1.5f;
    const ContactBlobShadowDesc mid_air = ComputeContactBlobShadow(airborne);
    REQUIRE(mid_air.visible);
    CHECK(mid_air.opacity < on_ground.opacity);
    CHECK(mid_air.radius_x < on_ground.radius_x);

    SpriteShadowCasterDesc high = grounded;
    high.foot_world_pos.y = 10.0f;
    CHECK_FALSE(ComputeContactBlobShadow(high).visible);
}

TEST_CASE("sprite_shadow clamps shallow sun directional cast length cleanly") {
    SpriteShadowCasterDesc caster{};
    caster.foot_world_pos = {0.0f, 0.0f, 0.0f};
    caster.ground_y = 0.0f;
    caster.sprite_width = 1.0f;
    caster.sprite_height = 2.0f;

    SpriteShadowLightDesc shallow_light{};
    shallow_light.dir_to_light = {1.0f, 0.05f, 0.0f};
    shallow_light.max_cast_distance = 3.0f;

    const SpriteShadowResult combined = ComputeSpriteShadows(SpriteShadowKind::Combined, caster, shallow_light);
    REQUIRE(combined.contact.visible);
    REQUIRE(combined.directional.visible);
    CHECK(combined.directional.cast_length <= shallow_light.max_cast_distance + 1e-4f);
    // Corners lie on the ground plane shifted by ground bias.
    for (const Vec3& c : combined.directional.corners) {
        CHECK(c.y == doctest::Approx(kDefaultGroundBiasY));
    }
    // Shadow projects opposite light +X direction.
    CHECK(combined.directional.corners[2].x < combined.directional.corners[1].x);

    SpriteShadowLightDesc below_horizon = shallow_light;
    below_horizon.dir_to_light = {0.0f, -0.5f, 0.0f};
    CHECK_FALSE(ComputeDirectionalBillboardShadow(caster, below_horizon).visible);
}
