#pragma once

#include <bof3/minigames_presentation.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {

struct Session;

class Combat {
public:
    Combat();
    void start(Session& game, u64 seed, bool boss = false, const engine::sim::AreaUnit* opponent = nullptr);
    [[nodiscard]] bool update(Session& game, u32 pressed, f32 dt = 1.0f / 60.0f);
    void draw(engine::sim::RenderFrameOutput& frame, f32 aspect = 16.0f / 9.0f) const;

    BossCatalog bosses;
    usize boss_index = 0;
    [[nodiscard]] bool defeated() const noexcept { return rewards_.game_over; }

private:
    enum class Action : u8 { Attack, Ability, Examine, Pilfer, Dragon, Herb, Defend, Escape };
    void advance(Session& game);
    void settle(Session& game);
    void enemy_turn(Session& game, BattleUnit& enemy);
    bool player_turn(Session& game, BattleUnit& actor);
    void hit(Session& game, BattleCommand cmd);
    void select_target(bool previous);
    void draw_commands(engine::sim::RenderFrameOutput& frame, const BattleUnit& actor, f32 scale) const;

    BattleSession battle_;
    SpellEffectGraph spells_;
    std::vector<BossPhaseDef> phases_;
    std::vector<TurnOrderEntry> turns_;
    std::vector<Str> available_genes_;
    std::vector<usize> selected_genes_;
    BattleRewardSummary rewards_;
    BattleFxBatch fx_;
    usize party_size_ = 0;
    usize turn_ = 0;
    usize target_ = 0;
    Action action_ = Action::Attack;
    Opt<usize> gene_cursor_;
    Str log_;
    f32 time_ = 0;
};

} // namespace bof3
