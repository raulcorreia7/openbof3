#pragma once
#include <bof3/content.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>
#include <cmath>

namespace bof3 {

enum class StoryPartyOp : u8 {
    None = 0,
    JoinWoodsTrio = 1,
    RemoveRei = 2,
    RejoinRei = 3,
    HealParty = 4,
    RemoveReiTeepo = 5,
    ResetToRyu = 6,
    JoinNina = 7,
    RemoveNina = 8,
    JoinMomo = 9,
    RemoveMomo = 10,
    JoinPeco = 11,
    RemovePeco = 12,
    JoinGarr = 13,
    RemoveGarr = 14,
    PartyRyuNinaMomo = 15,
    PartyRyuGarr = 16,
    PartyRyuGarrNina = 17,
    PartyRyuNinaRei = 18,
    PartyRyuReiGarr = 19,
};

class ScenarioRuntime {
public:
    void set_hero_name(StrView name) { hero_name_ = name; }
    void set_text_speed(usize chars_per_tick) noexcept { text_speed_ = std::max<usize>(1u, chars_per_tick); }
    void bind_session(FlagStore* flags, ScenarioProgress* progress, FadeState* fade, FieldArea* area,
                      engine::sim::LuauHost* luau = nullptr, ScreenEffectState* screen_effect = nullptr,
                      engine::sim::SimWorld* world = nullptr) noexcept {
        flags_ = flags;
        progress_ = progress;
        fade_ = fade;
        area_state_ = area;
        luau_ = luau;
        screen_effect_ = screen_effect;
        world_ = world;
    }
    [[nodiscard]] bool take_cage_rocked() noexcept { return std::exchange(cage_rocked_, false); }
    void message(Str text, i64 zenny);
    void start(const FieldMap& area, usize index, i64 zenny);
    bool enter_mine(const GameContent& content, i64 zenny, FieldStory& story, StrView area, u32 room, Opt<f32> x = {});
    bool enter_woods(const GameContent& content, i64 zenny, FieldStory& story, StrView area, Opt<Vec2> pos = {},
                     u32 room = 0);
    bool enter_chapter(const GameContent& content, i64 zenny, FieldStory& story, StrView area, Opt<Vec2> pos = {},
                       u32 room = 0, u32 party_size = 3);
    void opening(const GameContent& content, i64 zenny, FieldStory& story);
    void run(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 overlay, u32 scene, u32 step = 0);
    [[nodiscard]] Opt<ScenarioWarp> take_warp();
    [[nodiscard]] Opt<u32> take_encounter();
    [[nodiscard]] Opt<u32> take_party_change();
    [[nodiscard]] Opt<std::pair<u32, u32>> take_reward_item();
    [[nodiscard]] Opt<i64> take_reward_zenny();
    [[nodiscard]] Opt<u32> take_reward_gene();
    [[nodiscard]] bool commit_pending_chapter_advance(const GameContent& content, FieldStory& story);
    [[nodiscard]] bool defeat_continues() const noexcept;
    void victory(FieldStory& story);
    void defeat(FieldStory& story);
    bool interact(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 action);
    void update(u32 keys, f32 dt = 1.f / 60.f);
    void draw(engine::sim::HostBridge& host, f32 scale) const;
    [[nodiscard]] bool active() const noexcept {
        return dialogue_.active || choice_.active || chapter_ != nullptr || warp_.has_value() ||
               wood_chop_.remaining_sec > 0.0;
    }
    [[nodiscard]] Opt<StrView> lift_destination() const noexcept;
    [[nodiscard]] Opt<usize> selection() const noexcept { return choice_.committed_choice; }

private:
    void play(ScenarioScript script, i64 zenny);
    void resume();
    void advance();
    void stop();
    enum class CustomStep : u8 { None, Continue, Pause, Stop };
    CustomStep handle_custom_step(u32 scene, u32 index);
    void on_step_commit(u32 scene, u32 index);
    bool enter_chapter_entry(const GameContent& content, i64 zenny, FieldStory& story, u32 chapter, u32 area_num,
                             u32 room);
    bool dispatch_position_trigger(const GameContent& content, i64 zenny, FieldStory& story, u32 chapter, u32 area_num,
                                   Vec2 pos, u32 room, u32 party_size);
    void prime_warp(const GameContent& content, i64 zenny, FieldStory& story, u32 overlay, u32 area, u32 scene,
                    u32 step, ScenarioWarp warp);
    void rock_cage(u32 keys, f32 dt);
    void step_wood_chop(u32 keys, f32 dt);
    struct Cage {
        f64 remaining_sec = 0.0;
        f64 idle_sec = 0.0;
        f64 step_accum_sec = 0.0;
        u32 presses = 0;
        bool pressed = false;

        [[nodiscard]] bool active() const noexcept { return remaining_sec > 0.0; }
        [[nodiscard]] u32 remaining_ticks() const noexcept {
            return static_cast<u32>(std::max<i64>(0, std::llround(remaining_sec * 30.0)));
        }
    } cage_;
    struct WoodChop {
        f64 remaining_sec = 0.0;
        f64 cooldown_sec = 0.0;
        f64 step_accum_sec = 0.0;
        u32 logs = 0;
        bool ready = false;
        bool pressed = false;

        [[nodiscard]] bool active() const noexcept { return remaining_sec > 0.0; }
        [[nodiscard]] u32 remaining_ticks() const noexcept {
            return static_cast<u32>(std::max<i64>(0, std::llround(remaining_sec * 30.0)));
        }
    } wood_chop_;
    const GameContent* content_ = nullptr;
    FieldStory* story_ = nullptr;
    const ScenarioChapter* chapter_ = nullptr;
    const ScenarioStep* action_ = nullptr;
    u32 area_ = 0;
    Opt<ScenarioWarp> warp_;
    Str hero_name_ = "Ryu";
    Opt<u32> encounter_;
    std::vector<u32> party_changes_;
    Opt<std::pair<u32, u32>> reward_item_;
    Opt<i64> reward_zenny_;
    Opt<u32> reward_gene_;
    bool chapter_advance_pending_ = false;
    bool battle_defeated_ = false;
    bool pending_ = false;
    std::vector<ScenarioTarget> visited_;
    ScenarioScheduler scheduler_;
    DialogueSession dialogue_;
    DialogueChoice choice_;
    std::array<StrView, 2> lift_stops_{};
    i64 zenny_ = 0;
    usize text_speed_ = 1u;
    bool cage_rocked_ = false;
    FlagStore* flags_ = nullptr;
    ScenarioProgress* progress_ = nullptr;
    FadeState* fade_ = nullptr;
    FieldArea* area_state_ = nullptr;
    engine::sim::LuauHost* luau_ = nullptr;
    ScreenEffectState* screen_effect_ = nullptr;
    engine::sim::SimWorld* world_ = nullptr;
    f32 draw_phase_ = 0.0f;
};

} // namespace bof3
