#include <engine/client/draw_batcher.hpp>

#include <doctest/doctest.h>
#include <fixtures/allocation_counter.hpp>

namespace {

using namespace client;
using namespace rhi;

static_assert(sizeof(DrawIndirectCommand) == 16u);
static_assert(sizeof(DrawIndexedIndirectCommand) == 20u);

DrawPacket MakeIndexedPacket(u64 pso, u64 mat, u64 atlas, u32 depth, f32 tag_x, u32 index_count = 6u) {
    DrawPacket p{};
    p.key = DrawPacketKey{pso, mat, atlas, depth};
    p.index_count = index_count;
    p.indexed = true;
    p.color = Vec4{tag_x, 0.5f, 1.0f, 1.0f};
    return p;
}

TEST_CASE("draw_batcher: sorts by pipeline, material, atlas, depth and merges compatible batches") {
    DrawBatcher batcher{16u};
    batcher.BeginFrame();

    // Reject empty geometry packets.
    DrawPacket empty{};
    empty.indexed = true;
    empty.index_count = 0u;
    CHECK_FALSE(batcher.Submit(empty));

    REQUIRE(batcher.Submit(MakeIndexedPacket(2u, 1u, 1u, 0u, 20.0f)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 2u, 1u, 0u, 12.0f)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 2u, 0u, 11.0f)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 5u, 15.0f)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 1u, 10.0f)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 1u, 10.5f)));
    // Same key but different index_count must not merge.
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 1u, 10.75f, 12u)));

    DeviceCapabilities caps{};
    caps.supports_indirect_draw_first_instance = false;
    const DrawBatchStats stats = batcher.Build(caps);

    CHECK(stats.submitted_packets == 7u);
    CHECK(stats.batch_count == 6u);
    CHECK(stats.merged_packet_count == 1u);
    CHECK_FALSE(stats.indirect_first_instance_supported);
    CHECK(stats.indirect_command_count == 0u);
    CHECK(stats.indexed_indirect_command_count == 0u);
    CHECK(batcher.IndirectCommands().empty());
    CHECK(batcher.IndexedIndirectCommands().empty());

    const auto batches = batcher.Batches();
    REQUIRE(batches.size() == 6u);
    CHECK(batches[0].key == DrawPacketKey{1u, 1u, 1u, 1u});
    CHECK(batches[0].first_instance == 0u);
    CHECK(batches[0].instance_count == 2u);
    CHECK(batches[0].index_count == 6u);

    CHECK(batches[1].key == DrawPacketKey{1u, 1u, 1u, 1u});
    CHECK(batches[1].first_instance == 2u);
    CHECK(batches[1].instance_count == 1u);
    CHECK(batches[1].index_count == 12u);

    CHECK(batches[2].key == DrawPacketKey{1u, 1u, 1u, 5u});
    CHECK(batches[3].key == DrawPacketKey{1u, 1u, 2u, 0u});
    CHECK(batches[4].key == DrawPacketKey{1u, 2u, 1u, 0u});
    CHECK(batches[5].key == DrawPacketKey{2u, 1u, 1u, 0u});

    // Verify stable order of packed instances within the merged batch.
    const auto instances = batcher.Instances();
    REQUIRE(instances.size() == 7u);
    CHECK(instances[0].color.x == doctest::Approx(10.0f));
    CHECK(instances[1].color.x == doctest::Approx(10.5f));
    CHECK(instances[2].color.x == doctest::Approx(10.75f));
    CHECK(instances[6].color.x == doctest::Approx(20.0f));
}

TEST_CASE("draw_batcher: emits indirect draw commands only when first_instance is supported") {
    DrawBatcher batcher{8u};
    batcher.BeginFrame();

    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 0u, 1.0f, 6u)));
    REQUIRE(batcher.Submit(MakeIndexedPacket(1u, 1u, 1u, 0u, 2.0f, 6u)));

    DrawPacket non_indexed{};
    non_indexed.key = DrawPacketKey{2u, 1u, 1u, 0u};
    non_indexed.indexed = false;
    non_indexed.vertex_count = 3u;
    REQUIRE(batcher.Submit(non_indexed));
    REQUIRE(batcher.Submit(non_indexed));
    REQUIRE(batcher.Submit(non_indexed));

    DeviceCapabilities caps{};
    caps.supports_indirect_draw_first_instance = true;
    const DrawBatchStats stats = batcher.Build(caps);

    CHECK(stats.batch_count == 2u);
    CHECK(stats.merged_packet_count == 3u);
    CHECK(stats.indirect_first_instance_supported);
    CHECK(stats.indexed_indirect_command_count == 1u);
    CHECK(stats.indirect_command_count == 1u);

    const auto indexed_cmds = batcher.IndexedIndirectCommands();
    REQUIRE(indexed_cmds.size() == 1u);
    CHECK(indexed_cmds[0].index_count == 6u);
    CHECK(indexed_cmds[0].instance_count == 2u);
    CHECK(indexed_cmds[0].first_index == 0u);
    CHECK(indexed_cmds[0].vertex_offset == 0);
    CHECK(indexed_cmds[0].first_instance == 0u);

    const auto draw_cmds = batcher.IndirectCommands();
    REQUIRE(draw_cmds.size() == 1u);
    CHECK(draw_cmds[0].vertex_count == 3u);
    CHECK(draw_cmds[0].instance_count == 3u);
    CHECK(draw_cmds[0].first_vertex == 0u);
    CHECK(draw_cmds[0].first_instance == 2u);
}

TEST_CASE("draw_batcher: steady-state frame performs zero heap allocations") {
    constexpr usize kPacketCount = 64u;
    DrawBatcher batcher{kPacketCount};
    CHECK(batcher.Capacity() >= kPacketCount);

    DeviceCapabilities caps{};
    caps.supports_indirect_draw_first_instance = true;

    fixtures::AllocationCounter counter;
    u32 batch_total = 0u;
    for (u32 frame = 0u; frame < 60u; ++frame) {
        batcher.BeginFrame();
        for (u32 i = 0u; i < kPacketCount; ++i) {
            const u32 reverse_i = (kPacketCount - 1u) - i;
            REQUIRE(batcher.Submit(
                MakeIndexedPacket(reverse_i % 4u, reverse_i % 2u, 1u, reverse_i / 8u, static_cast<f32>(frame + i))));
        }
        batch_total += batcher.Build(caps).batch_count;
    }
    const u64 allocs = counter.Finish();

    CHECK(batch_total > 0u);
    REQUIRE_MESSAGE(allocs == 0u, "DrawBatcher steady-state frame allocated on the heap!");
}

} // namespace
