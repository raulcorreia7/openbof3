#pragma once

#include <bof3/content.hpp>
#include <bof3/minigames_presentation.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>
#include <utility>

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
    struct ScreenFlashRequest {
        Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
        f32 alpha = 0.45f;
        f32 decay = 4.5f;
        engine::sim::BlendMode blend = engine::sim::BlendMode::Additive;
    };
    void set_adult_era(bool enabled) noexcept { adult_era_ = enabled; }
    [[nodiscard]] Opt<ScreenFlashRequest> take_screen_flash() noexcept { return std::exchange(pending_flash_, {}); }
    [[nodiscard]] bool victory() const noexcept { return rewards_.victory; }
    [[nodiscard]] u32 boss_music() const noexcept { return boss_music_; }
    [[nodiscard]] u32 impacts() const noexcept { return impacts_; }
    [[nodiscard]] bool defeated() const noexcept { return rewards_.game_over; }

private:
    enum class Action : u8 { Attack, Ability, Examine, Pilfer, Dragon, Herb, Defend, Escape, Equip };
    static constexpr usize kPrimaryActionCount = 8u;
    struct ActiveSpellVfx {
        u32 spell_id = 0;
        Vec2 caster_pos{0.7f, 0.5f};
        Vec2 target_pos{0.25f, 0.5f};
        Vec4 color{1.0f, 0.85f, 0.35f, 0.85f};
        engine::sim::BlendMode blend = engine::sim::BlendMode::Additive;
        f32 timer = 0.0f;
        f32 duration = 0.45f;
        bool targets_all = false;
        u32 ring_count = 3u;
    };
    struct MemberExpSnapshot {
        Str name;
        u32 level = 1;
        ExpProgress exp{};
        bool alive = true;
    };
    void use_training_catalog();
    void add_opponent(const Enemy& foe);
    void add_encounter(const FieldMap& grid, u64 seed);
    void advance(Session& game);
    const Ability* ability(StrId id) const;
    bool cast(Session& game, BattleCommand cmd, const Ability& skill);
    bool pilfer(Session& game, BattleUnit& actor);
    bool use_consumable(Session& game, BattleUnit& actor, u64 proto_id);
    bool equip_in_battle(Session& game, BattleUnit& actor, u64 proto_id);
    void open_item_picker(const Session& game);
    void open_equip_picker(Session& game, const BattleUnit& actor);
    void trigger_spell_vfx(const BattleUnit& caster, const BattleUnit& target, u32 spell_id, u32 elements, bool aid,
                           bool targets_all);
    void queue_flash(Vec4 color, f32 alpha, f32 decay, engine::sim::BlendMode blend);
    void tick_actor_turn_end(BattleUnit& unit);
    void auto_party_turn(Session& game, BattleUnit& actor);
    void settle(Session& game);
    void react(BattleUnit& enemy, u32 elements = 0, bool attacked = false, bool physical = false);
    void withdraw(BattleUnit& enemy);
    void enemy_turn(Session& game, BattleUnit& enemy);
    bool player_turn(Session& game, BattleUnit& actor);
    void hit(Session& game, BattleCommand cmd);
    void select_target(bool previous);
    void select_ally(bool previous, bool allow_dead = false);
    [[nodiscard]] bool targeting_ally(const Session& game, const BattleUnit& actor) const;
    [[nodiscard]] bool targeting_dead_ally(const Session& game, const BattleUnit& actor) const;
    [[nodiscard]] Vec2 unit_screen_pos(const BattleUnit& unit) const;
    usize draw_side(engine::sim::RenderFrameOutput& frame, Span<const BattleUnit> side, u32 focus, f32 aspect,
                    f32 shake_x = 0.0f) const;
    void draw_vfx(engine::sim::RenderFrameOutput& frame, f32 aspect) const;
    static void draw_status_badges(engine::sim::RenderFrameOutput& frame, const BattleUnit& unit, f32 x, f32 y,
                                   f32 scale);
    void draw_commands(engine::sim::RenderFrameOutput& frame, const BattleUnit& actor, f32 scale, f32 aspect) const;
    void draw_results(engine::sim::RenderFrameOutput& frame, f32 scale, f32 aspect) const;

    Span<const engine::sim::RenderImage> enemy_art_{}, menu_art_{};
    const ScenarioCampaign* campaign_ = nullptr;
    Span<const BattleAnimation> party_animations_{}, enemy_animations_{};
    Span<const BossOverlayRecord> boss_overlays_{};
    Span<const SpellEffectRecord> spell_effects_{};
    std::vector<f32> attack_start_;
    BattleSession battle_;
    // The host owns the decoded catalogs for the module lifetime. A theft is local to one encounter.
    struct Opponent {
        const Enemy* record = nullptr;
        const BossOverlayRecord* overlay = nullptr;
        bool overlay_phase_fired = false;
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
    std::vector<bool> party_pajamas_;
    SpellEffectGraph training_spells_;
    bool training_ = true;
    bool adult_era_ = false;
    std::vector<BossPhaseDef> phases_;
    std::vector<TurnOrderEntry> turns_;
    std::vector<Str> available_genes_, gene_titles_, gene_descriptions_;
    std::vector<i32> gene_costs_;
    std::vector<usize> selected_genes_;
    std::vector<u64> battle_items_;
    std::vector<Str> battle_item_labels_, battle_item_descriptions_;
    std::vector<bool> battle_item_ally_, battle_item_revive_;
    std::vector<u64> battle_gear_;
    std::vector<Str> battle_gear_labels_, battle_gear_descriptions_;
    std::vector<ActiveSpellVfx> active_vfx_;
    std::vector<MemberExpSnapshot> exp_snapshots_;
    Opt<ScreenFlashRequest> pending_flash_;
    BattleRewardSummary rewards_;
    BattleFxBatch fx_;
    usize party_size_ = 0;
    usize turn_ = 0;
    usize target_ = 0;
    usize ally_target_ = 0;
    Action action_ = Action::Attack;
    Opt<usize> gene_cursor_, skill_cursor_, item_cursor_, equip_cursor_;
    usize stolen_ = 0, learned_ = 0;
    u32 boss_music_ = 0, impacts_ = 0, signal_ = 0, reactions_ = 0, spell_fx_count_ = 0;
    Str log_;
    f32 time_ = 0;
    f32 hit_shake_timer_ = 0.0f;
};

} // namespace bof3
