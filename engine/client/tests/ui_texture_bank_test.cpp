#include <engine/client/ui_texture_bank.hpp>
#include <engine/core/memory/arena.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

TEST_CASE("ui_texture_bank_test: validates_inputs_and_registers_sprites") {
    UITextureBank bank;
    const std::vector<byte> rgba(usize{4} * 4u * 4u, byte{255});

    CHECK(!bank.RegisterRgba("", 4u, 4u, rgba).has_value());
    CHECK(bank.RegisterRgba("", 4u, 4u, rgba).error() == UITextureError::EmptyName);
    CHECK(bank.RegisterRgba("zero", 0u, 4u, rgba).error() == UITextureError::InvalidDimensions);
    CHECK(bank.RegisterRgba("short", 4u, 4u, ByteSpan{rgba.data(), 10u}).error() == UITextureError::InvalidPixelBuffer);
    CHECK(bank.RegisterRgba("bad_uv", 4u, 4u, rgba, UIUVRect{0.8f, 0.0f, 0.2f, 1.0f}).error() ==
          UITextureError::InvalidUvRect);
    CHECK(
        bank.RegisterRgba("bad_slice", 4u, 4u, rgba, UIUVRect{}, UINineSliceBorders{3.0f, 3.0f, 1.0f, 1.0f}).error() ==
        UITextureError::InvalidNineSlice);

    const auto h1 = bank.RegisterRgba("panel_bg", 4u, 4u, rgba, UIUVRect{}, UINineSliceBorders{1.0f, 1.0f, 1.0f, 1.0f});
    REQUIRE(h1.has_value());
    CHECK(h1->IsValid());
    CHECK(bank.LiveCount() == 1u);
    CHECK(bank.RegisterRgba("panel_bg", 4u, 4u, rgba).error() == UITextureError::DuplicateName);

    const UISpriteSpec* spec = bank.get(*h1);
    REQUIRE(spec != nullptr);
    CHECK(spec->name == "panel_bg");
    CHECK(spec->has_nine_slice);
    CHECK(spec->rgba8.size() == rgba.size());
    CHECK(bank.GetByName("panel_bg") == spec);
    CHECK(bank.find("panel_bg") == *h1);
}

TEST_CASE("ui_texture_bank_test: generational_handles_reject_stale_access_after_reuse") {
    UITextureBank bank;
    const auto h1 = bank.RegisterSlot("icon_a", 7u, 16u, 16u);
    REQUIRE(h1.has_value());
    CHECK(bank.IsAlive(*h1));
    CHECK(bank.Unregister(*h1));
    CHECK(!bank.IsAlive(*h1));
    CHECK(bank.get(*h1) == nullptr);
    CHECK(bank.LiveCount() == 0u);
    CHECK(!bank.Unregister(*h1));

    const auto h2 = bank.RegisterSlot("icon_b", 8u, 16u, 16u);
    REQUIRE(h2.has_value());
    CHECK(h2->index == h1->index);
    CHECK(h2->generation != h1->generation);
    CHECK(!bank.IsAlive(*h1));
    CHECK(bank.get(*h1) == nullptr);
    CHECK(bank.IsAlive(*h2));
    CHECK(bank.get(*h2)->name == "icon_b");

    bank.clear();
    CHECK(bank.LiveCount() == 0u);
    CHECK(!bank.IsAlive(*h2));
    CHECK(bank.get(*h2) == nullptr);
}

TEST_CASE("ui_texture_bank_test: emits_plain_and_nine_slice_quads_with_clamping") {
    UITextureBank bank;
    const auto plain_h = bank.RegisterSlot("btn", 3u, 32u, 16u, UIUVRect{0.25f, 0.5f, 0.75f, 1.0f});
    REQUIRE(plain_h.has_value());
    const auto slice_h =
        bank.RegisterSlot("frame", 5u, 24u, 24u, UIUVRect{}, UINineSliceBorders{6.0f, 6.0f, 6.0f, 6.0f});
    REQUIRE(slice_h.has_value());

    core::VirtualArena arena(core::VirtualArenaConfig{.reserve_bytes = usize{64} * 1024u});
    ArenaUIDrawList draw_list(arena);

    const usize plain_count =
        EmitSpriteQuads(draw_list, *bank.get(*plain_h), UIRect{10.0f, 20.0f, 64.0f, 32.0f}, Vec4{1.0f}, 2u);
    REQUIRE(plain_count == 1u);
    const UIDrawQuad pq = draw_list.Quads()[0];
    CHECK(pq.texture_slot == 3u);
    CHECK(pq.uv_min.x == doctest::Approx(0.25f));
    CHECK(pq.uv_min.y == doctest::Approx(0.5f));
    CHECK(pq.uv_max.x == doctest::Approx(0.75f));
    CHECK(pq.uv_max.y == doctest::Approx(1.0f));

    draw_list.Reset();
    const usize slice_count =
        EmitSpriteQuads(draw_list, *bank.get(*slice_h), UIRect{0.0f, 0.0f, 100.0f, 80.0f}, Vec4{1.0f}, 4u);
    REQUIRE(slice_count == 9u);
    for (const UIDrawQuad& q : draw_list.Quads()) {
        CHECK(q.rect.w > 0.0f);
        CHECK(q.rect.h > 0.0f);
        CHECK(q.uv_min.x < q.uv_max.x);
        CHECK(q.uv_min.y < q.uv_max.y);
        CHECK(q.texture_slot == 5u);
    }

    // Destination smaller than border sum clamps corners proportionally without inverted quads.
    draw_list.Reset();
    const usize clamped_count =
        EmitSpriteQuads(draw_list, *bank.get(*slice_h), UIRect{0.0f, 0.0f, 8.0f, 6.0f}, Vec4{1.0f}, 4u);
    CHECK(clamped_count > 0u);
    for (const UIDrawQuad& q : draw_list.Quads()) {
        CHECK(q.rect.w > 0.0f);
        CHECK(q.rect.h > 0.0f);
        CHECK(q.uv_min.x < q.uv_max.x);
        CHECK(q.uv_min.y < q.uv_max.y);
    }
}

} // namespace
