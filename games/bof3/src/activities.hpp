#pragma once

#include <bof3/minigames_presentation.hpp>
#include <openbof3/sdk/host_bridge.hpp>
#include <openbof3/sdk/menu_edit.hpp>

namespace bof3 {

struct Session;

enum class Activity : u8 { Fishing, FairyVillage, Minigame, Shop, Inn, Master, Equipment, Skills, Party, Items, Camp };

class Activities {
public:
    void open(Session& game, Activity activity);
    [[nodiscard]] bool update(Session& game, u32 pressed, f32 dt);
    void draw(Session& game, engine::sim::RenderFrameOutput& frame, f32 aspect = 16.0f / 9.0f) const;
    [[nodiscard]] bool editing() const { return menu_.is_editing(); }

private:
    enum class Command : u8 {
        Cast,
        AdvanceDay,
        Job,
        Plate,
        Travel,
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
        Use
    };
    struct Entry {
        Command command;
        u64 id;
        std::vector<Str> choices;
    };

    void row(Command command, Str label, u64 id = 0, std::vector<Str> choices = {}, i32 value = 0);
    void refresh(Session& game);
    void roster_rows(Session& game);
    void apply(Session& game, const Entry& entry, usize value);
    void use_item(Session& game, const Entry& entry);
    void reel(Session& game, u32 pressed, f32 dt);
    void plate(usize index);

    Activity activity_ = Activity::Party;
    openbof3::sdk::SelectToEditController menu_;
    std::vector<Entry> entries_;
    usize member_ = 0;
    Str message_;
    CampSession camp_;
    FairyVillageState village_;
    FishingSession fishing_;
    f32 reel_time_ = 0.0f;
    f32 elapsed_ = 0.0f;
    ShisuSession shisu_;
    DesertNavigation desert_;
};

} // namespace bof3
