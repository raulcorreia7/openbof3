#pragma once
#include <bof3/content.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <array>

namespace bof3 {

class ScenarioRuntime {
public:
    void set_hero_name(StrView name) { hero_name_ = name; }
    void message(Str text, i64 zenny);
    void start(const FieldMap& area, usize index, i64 zenny);
    bool enter_mine(const GameContent& content, i64 zenny, FieldStory& story, StrView area, u32 room, Opt<f32> x = {});
    bool enter_woods(const GameContent& content, i64 zenny, FieldStory& story, StrView area, Opt<Vec2> pos = {},
                     u32 room = 0);
    void opening(const GameContent& content, i64 zenny, FieldStory& story);
    void run(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 overlay, u32 scene, u32 step = 0);
    [[nodiscard]] Opt<ScenarioWarp> take_warp();
    [[nodiscard]] Opt<u32> take_encounter();
    [[nodiscard]] Opt<u32> take_party_change();
    [[nodiscard]] Opt<std::pair<u32, u32>> take_reward_item();
    void victory(FieldStory& story);
    bool interact(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 action);
    void update(u32 keys, f32 dt = 1.f / 60.f);
    void draw(engine::sim::HostBridge& host, f32 scale) const;
    [[nodiscard]] bool active() const noexcept {
        return dialogue_.active || choice_.active || chapter_ != nullptr || warp_.has_value() || wood_chop_.ticks > 0;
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
    void prime_warp(const GameContent& content, i64 zenny, FieldStory& story, u32 area, u32 scene, u32 step,
                    ScenarioWarp warp);
    void rock_cage(u32 keys, f32 dt);
    void step_wood_chop(u32 keys, f32 dt);
    struct Cage {
        u32 ticks = 0;
        u32 idle = 0;
        u32 presses = 0;
        f32 fraction = 0;
        bool pressed = false;
    } cage_;
    struct WoodChop {
        u32 ticks = 0;
        u32 logs = 0;
        u32 cooldown = 0;
        f32 fraction = 0;
        bool ready = false;
        bool pressed = false;
    } wood_chop_;
    const GameContent* content_ = nullptr;
    FieldStory* story_ = nullptr;
    const ScenarioChapter* chapter_ = nullptr;
    const ScenarioStep* action_ = nullptr;
    u32 area_ = 0;
    Opt<ScenarioWarp> warp_;
    Str hero_name_ = "Ryu";
    Opt<u32> encounter_;
    Opt<u32> party_change_;
    Opt<std::pair<u32, u32>> reward_item_;
    bool pending_ = false;
    std::vector<ScenarioTarget> visited_;
    ScenarioScheduler scheduler_;
    DialogueSession dialogue_;
    DialogueChoice choice_;
    std::array<StrView, 2> lift_stops_{};
    i64 zenny_ = 0;
};

} // namespace bof3
