#pragma once

#include <bof3/game_state.hpp>

namespace bof3 {

struct Session;
struct WorldMapGraph;

struct DiarySummary {
    Str leader_name;
    u32 leader_level = 0;
    u32 chapter = 0;
    Str area_id;
    i64 zenny = 0;
    f64 play_seconds = 0.0;
    u32 party_count = 0;
};

// Keep session saves independent of entity handles, transient map actors and pool order.
[[nodiscard]] std::vector<byte> write_diary(const Session& game);
[[nodiscard]] bool read_diary(Session& game, ByteSpan bytes, const WorldMapGraph* map = nullptr);
[[nodiscard]] Opt<DiarySummary> peek_diary_summary(ByteSpan bytes);

[[nodiscard]] SaveBlob capture_party_state(const engine::sim::SimWorld& world, const FieldArea& area,
                                           const Party& party, const Inventory& inv);
void restore_party_state(engine::sim::SimWorld& world, const SaveBlob& blob, FieldArea& out_area, Party& out_party,
                         Inventory& out_inv);

} // namespace bof3
