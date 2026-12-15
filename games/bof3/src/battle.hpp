#pragma once

#include <bof3/content.hpp>
#include <bof3/minigames_presentation.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>

namespace bof3 {

struct Session;

class Combat {
public:
    void configure(const GameContent& host);
    void start(Session& game, u64 seed, bool boss = false, const Enemy* opponent = nullptr,
               const FieldMap* scripted = nullptr, u32 script_id = 0);
    [[nodiscard]] bool update(Session& game, u32 pressed, f32 dt = 1.0f / 60.0f);
    void draw(engine::sim::RenderFrameOutput& frame, f32 aspect = 16.0f / 9.0f) const;

    BossCatalog bosses;
    usize boss_index = 0;
    [[nodiscard]] bool victory() const noexcept { return rewards_.victory; }
    [[nodiscard]] u32 boss_music() const noexcept { return boss_music_; }
    [[nodiscard]] u32 impacts() const noexcept { return impacts_; }
    [[nodiscard]] bool defeated() const noexcept { return rewards_.game_over; }

private:
    enum class Action : u8 { Attack, Ability, Examine, Pilfer, Dragon, Herb, Defend, Escape };
    void use_training_catalog();
    void add_opponent(const Enemy& foe);
    void add_encounter(const FieldMap& grid, u64 seed);
    void advance(Session& game);
    const Ability* ability(StrId id) const;
    bool cast(Session& game, BattleCommand cmd, const Ability& skill);
    bool pilfer(Session& game, BattleUnit& actor);
    void settle(Session& game);
    void react(BattleUnit& enemy, u32 elements = 0, bool attacked = false, bool physical = false);
    void withdraw(BattleUnit& enemy);
    void enemy_turn(Session& game, BattleUnit& enemy);
    bool player_turn(Session& game, BattleUnit& actor);
    void hit(Session& game, BattleCommand cmd);
    void select_target(bool previous);
    usize draw_side(engine::sim::RenderFrameOutput& frame, Span<const BattleUnit> side, u32 focus, f32 aspect) const;
    void draw_commands(engine::sim::RenderFrameOutput& frame, const BattleUnit& actor, f32 scale, f32 aspect) const;

    Span<const engine::sim::RenderImage> enemy_art_{}, menu_art_{};
    const ScenarioCampaign* campaign_ = nullptr;
    Span<const BattleAnimation> party_animations_{}, enemy_animations_{};
    std::vector<f32> attack_start_;
    BattleSession battle_;
    // The host owns the decoded catalogs for the module lifetime. A theft is local to one encounter.
    struct Opponent {
        const Enemy* record = nullptr;
        bool robbed = false;
        bool fled = false;
        u32 flags = 0;
        const Tactics* tactics = nullptr;
        std::vector<u8> triggered{};
        std::vector<u8> resistances{};
    };
    Span<const Ability> abilities_{};
    std::vector<std::vector<const Enemy*>> boss_records_;
    std::vector<Opponent> opponents_;
    std::vector<std::array<u8, 9>> party_resistances_;
    std::vector<Str> party_splices_;
    std::vector<std::pair<bool, bool>> party_ap_rings_;
    SpellEffectGraph training_spells_;
    bool training_ = true;
    std::vector<BossPhaseDef> phases_;
    std::vector<TurnOrderEntry> turns_;
    std::vector<Str> available_genes_, gene_titles_, gene_descriptions_;
    std::vector<i32> gene_costs_;
    std::vector<usize> selected_genes_;
    BattleRewardSummary rewards_;
    BattleFxBatch fx_;
    usize party_size_ = 0;
    usize turn_ = 0;
    usize target_ = 0;
    Action action_ = Action::Attack;
    Opt<usize> gene_cursor_, skill_cursor_;
    usize stolen_ = 0, learned_ = 0;
    u32 boss_music_ = 0, impacts_ = 0, signal_ = 0, reactions_ = 0;
    Str log_;
    f32 time_ = 0;
};

} // namespace bof3
