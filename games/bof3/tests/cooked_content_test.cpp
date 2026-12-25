#include <bof3/assets/schema/cooked_content.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3;

TEST_CASE("cooked content round-trips header, catalog, images, anim shards, and FieldMap with false-branch patches") {
    CookedContentHeader hdr{};
    hdr.area_count = 3u;
    hdr.enemy_anim_shard_count = 2u;
    const auto hdr_bytes = EncodeCookedHeader(hdr);
    const auto decoded_hdr = DecodeCookedHeader(hdr_bytes);
    REQUIRE(decoded_hdr.has_value());
    CHECK(decoded_hdr->schema == GameContent::kSchema);
    CHECK(decoded_hdr->area_count == 3u);
    CHECK(decoded_hdr->enemy_anim_shard_count == 2u);
    CHECK_FALSE(DecodeCookedHeader(ByteSpan{hdr_bytes.data(), 4u}).has_value());

    GameContent src{};
    src.system_messages = {"", "Found {item}!", "{zenny} zenny"};
    src.items.push_back(Item{.name = "Herb", .id = 1u, .category = 0u, .price = 10, .pwr = 0, .def = 0, .agl = 0});
    src.abilities.push_back(Ability{.name = "Flare",
                                    .id = 7u,
                                    .cost = 6u,
                                    .power = 20u,
                                    .elements = 0u,
                                    .type = 0u,
                                    .flags = 0u,
                                    .ability_flags = 0u});
    src.stores.push_back(Shop{.slots = {{0u, 1u}, {1u, 3u}}});
    src.enemy_catalog.push_back(Enemy{
        .name = "Eye Goo", .id = 12u, .hp = 24, .pwr = 6, .def = 2, .agl = 4, .xp = 8, .money = 5, .sprite_id = 12u});
    src.area_manifest.push_back(AreaEntry{.area_id = "area024", .emi_path = "AREA024.EMI", .index = 24u});
    src.scores = {"bgm01"};
    src.score_media_ids = {11u};
    src.battle_packages = {"btl01"};
    src.battle_media_ids = {21u};
    src.xa_media_ids = {31u, 32u};

    const auto cat_bytes = EncodeCookedCatalog(src);
    GameContent dst{};
    const auto cat_res = DecodeCookedCatalog(cat_bytes, dst);
    REQUIRE(cat_res.has_value());
    CHECK(dst.system_messages == src.system_messages);
    REQUIRE(dst.items.size() == 1u);
    CHECK(dst.items[0].name == "Herb");
    REQUIRE(dst.enemy_catalog.size() == 1u);
    CHECK(dst.enemy_catalog[0].id == 12u);
    CHECK(dst.score_media_ids == std::vector<u32>{11u});
    CHECK(dst.battle_media_ids == std::vector<u32>{21u});
    CHECK(dst.xa_media_ids == std::vector<u32>{31u, 32u});

    sim::RenderImage img{};
    img.width = 1u;
    img.height = 1u;
    img.rgba = {byte{255}, byte{128}, byte{64}, byte{255}};
    const std::vector<sim::RenderImage> sparse_in{{}, img};
    const auto img_bytes = EncodeRenderImageTable(sparse_in, true);
    const auto img_out = DecodeRenderImageTable(img_bytes);
    REQUIRE(img_out.has_value());
    REQUIRE(img_out->size() == 2u);
    CHECK((*img_out)[0].width == 0u);
    CHECK((*img_out)[1].rgba == img.rgba);

    BattleAnimation anim{};
    anim.idle.loop_start = 0u;
    anim.idle.frames.push_back(img);
    anim.idle.steps.push_back(BattleStep{.end_tick = 8u, .frame = 0u});
    const std::vector<BattleAnimation> anims{{}, anim};
    const auto shards = EncodeBattleAnimationShards(anims, 1u);
    REQUIRE(shards.size() == 1u);
    std::vector<BattleAnimation> decoded_anims;
    REQUIRE(DecodeBattleAnimationShard(shards[0], decoded_anims).has_value());
    REQUIRE(decoded_anims.size() == 2u);
    CHECK(decoded_anims[1].idle.steps.size() == 1u);

    FieldMap area{};
    area.area_id = "area024";
    area.display_name = "Dauna Mine";
    area.width = 2u;
    area.height = 1u;
    area.tiles = {0u, 0x10u};
    area.cell_codes = {0x01u, 0x21u};
    area.setup_lists = {{0x01u, 0xFFu}};
    area.corner_heights = {{0.0f, 0.0f, 0.0f, 0.0f}, {0.5f, 0.5f, 0.5f, 0.5f}};
    area.lifted_corner_heights = {{1.0f, 1.0f, 1.0f, 1.0f}, {1.5f, 1.5f, 1.5f, 1.5f}};
    area.cell_flags = {CellFlags::None, CellFlags::Blocked};
    area.grid = {1u, 2u};
    CellPatch patch{};
    patch.x = 1u;
    patch.y = 0u;
    patch.gate = 0xFC01u;
    patch.grid = 3u;
    patch.code = 0x00u;
    patch.flags = CellFlags::None;
    patch.corners = {0.25f, 0.25f, 0.25f, 0.25f};
    patch.has_corners = true;
    patch.has_false_branch = true;
    patch.false_grid = 4u;
    patch.false_code = 0x10u;
    patch.false_flags = CellFlags::Blocked;
    patch.false_corners = {0.75f, 0.75f, 0.75f, 0.75f};
    patch.false_has_corners = true;
    area.cell_patches.push_back(patch);
    TileAnimation ta{};
    ta.slot = 1u;
    ta.period = 4u;
    ta.gate_kind = TileAnimGate::LookOrShop;
    ta.gate_flag = 0xFC01u;
    ta.frames = {{1u, 2u}, {3u, 3u}};
    area.animations.push_back(ta);
    Placement npc{};
    npc.id = 9u;
    npc.talk_ref = 0x8000u;
    npc.script_program = {0x10u, 0x03u};
    area.placements.push_back(npc);

    const auto area_bytes = EncodeFieldMap(area);
    const auto decoded_area = DecodeFieldMap(area_bytes);
    REQUIRE(decoded_area.has_value());
    CHECK(decoded_area->cell_codes == area.cell_codes);
    CHECK(decoded_area->setup_lists == area.setup_lists);
    REQUIRE(decoded_area->cell_patches.size() == 1u);
    CHECK(decoded_area->cell_patches[0].has_false_branch);
    CHECK(decoded_area->cell_patches[0].false_grid == 4u);
    CHECK(decoded_area->cell_patches[0].false_code == 0x10u);
    CHECK(decoded_area->cell_patches[0].false_flags == CellFlags::Blocked);
    CHECK(decoded_area->cell_patches[0].false_has_corners);
    CHECK(decoded_area->cell_patches[0].false_corners[0] == doctest::Approx(0.75f));
    REQUIRE(decoded_area->animations.size() == 1u);
    CHECK(decoded_area->animations[0].gate_kind == TileAnimGate::LookOrShop);
    CHECK(decoded_area->animations[0].gate_flag == 0xFC01u);
    REQUIRE(decoded_area->placements.size() == 1u);
    CHECK(decoded_area->placements[0].talk_ref == 0x8000u);
    CHECK(decoded_area->placements[0].script_program == std::vector<u8>{0x10u, 0x03u});
}

} // namespace
