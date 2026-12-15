#pragma once

// Complete Slice 4 Minigames & Presentation Data (RW-45..50):
//   - RW-45: Fishing (rod/lure Bate tackle, cast, bite/hook/tension sim, spot catalog)
//   - RW-46: Fairy Village (all 6 commu00..05 scenes, uncapped fairies/rooms, 9 jobs, growth)
//   - RW-47: Desert of Death (North Star / False North Star heading & Oasis), Shisu, Contest, Beyd, Ingredient Hunt
//   - RW-48: HD-2D Battle/Field Effects (CLUT palette anim, damage popups, screen flash)
//   - RW-49: Sound Cue & Proximity SE Attenuation
//   - RW-50: Movie Playback Request (MPEG-1 primary / optional VP9 WebM)
// Zero legacy deps (ZERO sdk_content_retail, ZERO game_legacy.{dll,so,dylib}, ZERO SDL3).

#include <bof3/battle_engine.hpp>
#include <engine/core/format_adapters.hpp>

#include <array>
#include <vector>

namespace bof3 {

// --- RW-45: Fishing ---

struct FishingTackle {
    StrId rod_id = "rod.bamboo"_id;
    StrId lure_id = "lure.worm"_id;
    f32 max_cast_distance = 24.0f;
    f32 line_strength = 100.0f;
};

struct FishingCatch {
    Str fish_id;
    f32 length_cm = 0.0f;
    u32 points = 0;
};

struct FishingSession {
    Str spot_id;
    FishingTackle tackle;
    f32 cast_distance = 0.0f;
    f32 line_tension = 0.0f;
    bool hooked = false;
    std::vector<FishingCatch> catches;
    engine::core::RngHub rng;

    void enter_spot(StrView spot, u64 seed);
    void cast(f32 power_ratio) noexcept;
    [[nodiscard]] Opt<FishingCatch> step_reel(f32 reel_input, f32 dt);
};

// --- RW-46: Fairy Village (commu00..05) ---

enum class FairyJob : u8 {
    Idle = 0,
    Hunting,
    Clearing,
    Building,
    Shop,
    Inn,
    CopyShop,
    Expedition,
    Music,
    Casino,
    Scholar,
    Antiques,
    Fortune,
    Gift,
};

struct FairyEntity {
    u32 id = 0;
    Str name;
    FairyJob job = FairyJob::Idle;
    u32 diligence = 50;
    u32 skill = 50;
    std::array<u32, 4> aptitude{};
};

struct FairyRoom {
    Str scene_id; // commu00..05 or custom mod scene
    FairyJob specialty = FairyJob::Shop;
    u32 progress = 0;
    u32 build_threshold = 100;
    bool built = false;
};

struct FairyVillageState {
    std::vector<FairyEntity> fairies;
    std::vector<FairyRoom> rooms;
    i64 food_stock = 10;
    u32 generation_ticks = 0;
    u32 culture = 0;
    u64 copy_item = 0;
    u32 delivery_day = 0;
    u64 expedition_item = 0;
    u32 return_day = 0;
    u32 gift = 0;

    void init_default_commu_scenes();
    void add_fairy(StrView name, FairyJob job);
    void step_village_tick();
    [[nodiscard]] usize built_room_count() const noexcept;
};

// --- RW-47: Desert of Death, Shisu & Field Minigames ---

struct DesertNavigation {
    Vec2 position{0.0f, 0.0f};
    f32 heading_deg = 0.0f; // 0 deg = True North Star
    f32 false_star_deg = 35.0f;
    bool reached_oasis = false;
    u32 nights_elapsed = 0;

    u32 water = 16;
    void steer_toward_north_star(f32 step_distance) noexcept;
    void walk_night(u32 direction) noexcept;
};

struct ShisuRecipe {
    std::array<u32, 4> portions{};
    u32 kneads = 0;
    [[nodiscard]] bool knead() noexcept;
    [[nodiscard]] bool balanced() const noexcept;
};

struct VillageCasino {
    std::array<u32, 9> deck{};
    static constexpr usize code_length = 3;
    std::array<u32, code_length> digits{1, 2, 3};
    usize turned = 0;
    u32 attempts = 0;
    i64 stake = 1;
    i64 pot = 0;
    engine::core::RngHub rng;
    void shuffle();
    [[nodiscard]] std::pair<u32, u32> compare_digits() const noexcept;
};

struct ShisuSession {
    std::vector<StrId> requested_order;
    std::vector<StrId> plated_order;
    u32 score = 0;

    void start_order(std::vector<StrId> order);
    void plate_item(StrId topping);
    [[nodiscard]] u32 evaluate_score() noexcept;
};

struct FieldMinigameProgress {
    bool contest_won = false;
    u32 beyd_training_rounds = 0;
    u32 ingredients_collected = 0;
    u32 ingredients_required = 4;

    [[nodiscard]] bool ingredient_hunt_complete() const noexcept {
        return ingredients_collected >= ingredients_required;
    }
};

// --- RW-48: HD-2D Battle/Field Effects ---

struct ClutPaletteAnim {
    StrId palette_id;
    f32 phase = 0.0f;
    f32 speed = 1.0f;
};

struct DamagePopup {
    Vec3 world_pos{0.0f};
    i64 value = 0;
    bool critical = false;
    f32 lifetime = 0.8f;
};

struct ScreenFlashPass {
    f32 r = 1.0f;
    f32 g = 1.0f;
    f32 b = 1.0f;
    f32 intensity = 0.0f;
};

struct BattleFxBatch {
    std::vector<ClutPaletteAnim> palette_anims;
    std::vector<DamagePopup> popups;
    ScreenFlashPass flash;

    void emit_damage(Vec3 pos, i64 dmg, bool crit);
    void trigger_flash(f32 r, f32 g, f32 b, f32 intensity) noexcept;
    void step(f32 dt);
};

// --- RW-49: Proximity SE ---

struct ProximitySeEmitter {
    StrId cue_id;
    Vec3 position{0.0f};
    f32 max_distance = 30.0f;
    f32 base_gain = 1.0f;
};

[[nodiscard]] f32 compute_proximity_gain(Vec3 listener_pos, const ProximitySeEmitter& emitter) noexcept;

// --- RW-50: Movie Playback Request (MPEG-1 primary, optional VP9/WebM) ---

struct MoviePlaybackRequest {
    Str asset_path;
    engine::core::MovieCodec codec = engine::core::MovieCodec::Av1Webm;
    bool skippable = true;
};

} // namespace bof3
