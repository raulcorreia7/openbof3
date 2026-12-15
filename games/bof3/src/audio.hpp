#pragma once

#include <engine/sim/host_bridge.hpp>

namespace bof3 {
using namespace engine::types;

enum class Page : u8;
class Combat;
struct Session;

class GameAudio {
public:
    // The scenario stream plays for 570 double-speed CD sectors at 150 sectors/s.
    static constexpr u32 gene_ticks = 570 * 60 / 150;
    void gene_found(engine::sim::HostBridge& host);
    void tick(engine::sim::HostBridge& host, const Session& game, const Combat& combat, Page page, u32 keys);

private:
    void bind(const engine::sim::HostBridge& host);
    std::vector<u32> scores_;
    struct BattleMusic {
        u32 theme = 0, victory = 0, defeat = 0;
    };
    std::vector<BattleMusic> battles_;
    BattleMusic late_battle_;
    u32 gene_track_ = 0;
    u32 impacts_ = 0;
    Page previous_{};
    bool title_ = true;
};

} // namespace bof3
