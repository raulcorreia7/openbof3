#pragma once
#include <bof3/content.hpp>
#include <bof3/minigames_presentation.hpp>
#include <openbof3/sdk/host_bridge.hpp>
#include <openbof3/sdk/menu_edit.hpp>

namespace bof3 {

struct Session;

enum class Activity : u8 { Fishing, FairyVillage, Minigame, Shop, Inn, Master, Equipment, Skills, Party, Items, Camp };
enum class ActivityAction : u8 { None, SaveDiary, OpenParty, OpenSkills };

class Activities {
public:
    void set_keep_lures(bool enabled) { keep_lures_ = enabled; }
    void open(Session& game, Activity activity, Opt<u32> service = std::nullopt);
    void on_battle_victory(Session& game);
    [[nodiscard]] bool update(Session& game, u32 pressed, f32 dt);
    void draw(Session& game, engine::sim::RenderFrameOutput& frame, f32 aspect = 16.0f / 9.0f,
              engine::sim::HostBridge* host = nullptr) const;
    [[nodiscard]] bool editing() const { return menu_.is_editing(); }
    [[nodiscard]] ActivityAction take_action() noexcept { return std::exchange(pending_action_, ActivityAction::None); }
    [[nodiscard]] bool take_inn_rested() noexcept { return std::exchange(inn_rested_, false); }

private:
    enum class Command : u8 {
        Cast,
        Spot,
        Trade,
        View,
        Rod,
        Lure,
        Store,
        AdvanceDay,
        Job,
        Visit,
        Select,
        Play,
        Branch,
        Copy,
        Explore,
        Fortune,
        Gift,
        RestFree,
        Buy,
        Sell,
        Rest,
        Talk,
        Member,
        Apprentice,
        Equip,
        Remove,
        Record,
        Teach,
        Formation,
        Leader,
        Swap,
        Use,
        SaveDiary,
        OpenParty,
        OpenSkills
    };
    struct Entry {
        Command command;
        u64 id;
        std::vector<Str> choices;
    };

    void row(Command command, Str label, u64 id = 0, std::vector<Str> choices = {}, i32 value = 0);
    void refresh(Session& game);
    void roster_rows(Session& game);
    void shop_rows(Session& game);
    void fishing_rows(const Session& game);
    void cast(const Session& game);
    void consume_lure(Session& game);
    void trade(Session& game, usize index);
    struct Offer {
        u64 reward;
        std::vector<std::pair<u64, i64>> costs;
    };
    void catch_fish(Session& game, FishingCatch& fish);
    [[nodiscard]] Str selected_help(const Session& game) const;
    void apply(Session& game, const Entry& entry, usize value);
    void use_item(Session& game, const Entry& entry);
    void reel(Session& game, u32 pressed, f32 dt);
    enum class Page : u8 {
        Home,
        Shisu,
        Desert,
        HighLow,
        Numbers,
        Merchants,
        Store,
        Antiques,
        Copy,
        Expedition,
        Ingredients,
        Well,
        Album,
        Jukebox
    };
    struct Well {
        u32 depth = 0, lowered = 0, turns = 0;
        u32 previous = 0;
        f32 timeout = 0;
    };
    void well_action(Session& game, u32 pressed, f32 dt);
    [[nodiscard]] static u32 best_length(const Session& game, u32 fish);
    void game_rows(Session& game);
    void village_rows(Session& game);
    void game_action(Session& game, const Entry& entry, usize value);
    void play(Session& game, u64 action);
    void village_tick(Session& game);
    void recruit(const Session& game);
    [[nodiscard]] Str game_detail() const;
    [[nodiscard]] usize page_size() const;
    [[nodiscard]] Str game_help(const Session& game, const Entry& entry) const;
    void draw_game(engine::sim::HostBridge& host, f32 scale) const;

    Activity activity_ = Activity::Party;
    openbof3::sdk::SelectToEditController menu_;
    std::vector<Entry> entries_;
    usize member_ = 0;
    usize store_ = 0;
    Opt<u32> service_;
    std::vector<const bof3::Item*> rods_, lures_, fish_;
    std::vector<Str> spots_;
    std::vector<Offer> offers_;
    usize spot_ = 0;
    usize rod_ = 0;
    usize lure_ = 0;
    Str message_;
    CampSession camp_;
    FairyVillageState village_;
    FishingSession fishing_;
    Well well_{};
    f32 cast_time_ = 0.0f;
    f32 reel_time_ = 0.0f;
    f32 elapsed_ = 0.0f;
    Page page_ = Page::Home;
    usize parent_cursor_ = 0;
    u32 caught_ = 0;
    bool village_art_ = false;
    bool keep_lures_ = false;
    ActivityAction pending_action_ = ActivityAction::None;
    bool inn_rested_ = false;
    ShisuRecipe shisu_;
    VillageCasino casino_;
    DesertNavigation desert_;
    u32 shop_qty_ = 1u;
    u8 item_tab_ = 0u;
    bool status_detail_ = false;
    bool sell_only_shop_ = false;
    usize jukebox_track_ = 0u;
    f32 fishing_aim_ = 0.5f;
    f32 fishing_tension_ = 0.0f;
    u32 fishing_tech_ = 0u;
    bool desert_night_ = true;
    u32 desert_water_ = 100u;
    u32 village_battle_wins_ = 0u;
};

} // namespace bof3
