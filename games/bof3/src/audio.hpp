#pragma once

#include <engine/sim/host_bridge.hpp>

#include <ankerl/unordered_dense.h>

namespace bof3 {
using namespace engine::types;

enum class Page : u8;
class Combat;
struct Session;

class GameAudio {
public:
    // The scenario stream plays for 570 double-speed CD sectors at 150 sectors/s.
    static constexpr u32 gene_ticks = 570 * 60 / 150;
    void set_mix(f32 master, f32 music, f32 sfx, bool mono) noexcept;
    void gene_found(engine::sim::HostBridge& host);
    void inn_rest(engine::sim::HostBridge& host);
    void play_xa(engine::sim::HostBridge& host, u32 channel);
    static void play_spatial(engine::sim::RenderFrameOutput& frame, u32 effect_id, Vec3 world_pos, f32 gain = 1.0f);
    void tick(engine::sim::HostBridge& host, const Session& game, const Combat& combat, Page page, u32 keys);

private:
    void bind(const engine::sim::HostBridge& host);
    std::vector<u32> scores_;
    struct BattleMusic {
        u32 theme = 0, victory = 0, defeat = 0;
    };
    std::vector<BattleMusic> battles_;
    BattleMusic late_battle_;
    ankerl::unordered_dense::map<u32, u32> xa_tracks_;
    u32 gene_track_ = 0;
    u32 inn_track_ = 0;
    f32 master_ = 1.0f;
    f32 music_ = 1.0f;
    f32 sfx_ = 1.0f;
    bool mono_ = false;
    u32 impacts_ = 0;
    Page previous_{};
    bool title_ = true;
};

} // namespace bof3
