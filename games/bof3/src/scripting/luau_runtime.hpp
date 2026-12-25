#pragma once

// External mod and DLC scripting runtime layered over sim::LuauHost.
// Base gameplay remains 100% native C++23; LuauRuntime loads optional external packs
// across Factorio-style Stage 1 (data -> data-updates -> data-final-fixes) and Stage 2 (control).

#include <bof3/audio_cues.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/area_registry.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <functional>
#include <utility>
#include <vector>

namespace bof3::scripting {

using namespace core;

struct RuntimeHooks {
    std::function<void(GameMode)> on_set_mode;
    std::function<void(u32 area_index, Vec2 spawn, bool push_return)> on_warp;
    std::function<void(u32 area_index, u32 encounter_slot, bool scripted)> on_start_battle;
    std::function<void(u32 area_index, usize message_index)> on_start_dialogue;
    std::function<void(u32 store_index)> on_open_shop;
    std::function<void(StrView area_id, i32 track)> on_play_music;
    std::function<void(StrView cue_name)> on_play_sound;
    std::function<void(StrView message)> on_notify;
    std::function<void(StrView weather, f32 intensity)> on_set_weather;
};

struct CustomCharacterProto {
    static constexpr i64 kDefaultMaxHp = 100;
    static constexpr i64 kDefaultMaxAp = 20;
    static constexpr i64 kDefaultStat = 10;
    static constexpr i64 kDefaultLuck = 5;

    Str id;
    Str name;
    u32 character_id = 0u;
    u8 age_stage = 0u;
    i64 level = 1;
    i64 max_hp = kDefaultMaxHp;
    i64 max_ap = kDefaultMaxAp;
    i64 power = kDefaultStat;
    i64 defense = kDefaultStat;
    i64 agility = kDefaultStat;
    i64 intelligence = kDefaultStat;
    i64 luck = kDefaultLuck;
};

struct CustomAreaTrigger {
    Str id;
    u32 area_index = 0u;
    Vec2 origin{0.0f};
    Vec2 size{1.0f};
    bool once = false;
    bool fired = false;
    Str banner;
    Str event_name;
    f64 payload = 0.0;
    Str warp_area;
    Opt<Vec2> warp_pos{};
};

class LuauRuntime {
public:
    static constexpr usize kFormulaPipelineCount = 16u;
    static constexpr std::array<StrView, kFormulaPipelineCount> kFormulaPipelines{{
        "battle.damage",
        "battle.hit",
        "battle.crit",
        "battle.turn_speed",
        "battle.ex_turn",
        "battle.escape",
        "battle.exp",
        "battle.zenny",
        "character.stat",
        "dragon.ap_drain",
        "field.move_speed",
        "field.encounter_rate",
        "shop.buy_price",
        "shop.sell_price",
        "fishing.tension",
        "fairy.growth",
    }};

    LuauRuntime(sim::SimWorld& world, GameContext& ctx, const GameContent* base_content = nullptr,
                sim::LuauQuotas quotas = {});
    ~LuauRuntime();

    LuauRuntime(const LuauRuntime&) = delete;
    LuauRuntime& operator=(const LuauRuntime&) = delete;

    void SetHooks(RuntimeHooks hooks);

    // Seeds LuauHost::Prototypes() from base GameContent (catalog, items, abilities, stores, area_manifest).
    void SeedPrototypes();

    // Materializes Stage-1 prototypes back into the live GameContent overlay, DomainRegistry, catalogs, and FieldMaps.
    void MaterializePrototypes();

    // Runs Stage 1 (data -> data-updates -> data-final-fixes), materializes overlays, and runs Stage 2 (control).
    [[nodiscard]] Expected<void, sim::LuauError> LoadMods(Span<const sim::ModScriptSet> ordered_mods,
                                                          const sim::ControlActivation& activation = {});

    // Loads optional data.luau, data-updates.luau, data-final-fixes.luau, and control.luau via HostServices::VFS.
    [[nodiscard]] Expected<void, sim::LuauError> LoadPackFromVFS(struct openbof::HostServices::VFS vfs, StrView pack_id,
                                                                 StrView pack_prefix,
                                                                 const sim::ControlActivation& activation = {});

    // Live transactional hot-reload of a single mod's control script.
    [[nodiscard]] Expected<void, sim::LuauError> ReloadMod(StrView mod_id, StrView new_control_source);

    // Evaluates one of the 16 formula RulePipelines (or any custom mod pipeline).
    [[nodiscard]] std::pair<f64, bool> EvaluateRule(core::StrID pipeline, f64 value, StrView tag = {},
                                                    Span<const std::pair<StrView, f64>> params = {});

    // Evaluates custom_area_trigger regions for area_index at position; returns number of triggers fired.
    usize StepCustomTriggers(u32 area_index, Vec2 position);

    void PersistModSaves();
    void RestoreModSaves();

    [[nodiscard]] sim::LuauHost& Host() noexcept { return m_host; }
    [[nodiscard]] const sim::LuauHost& Host() const noexcept { return m_host; }
    [[nodiscard]] const GameContent& Content() const noexcept { return m_overlay_content; }
    [[nodiscard]] systems::DomainRegistry& Domains() noexcept { return m_domains; }
    [[nodiscard]] const systems::DomainRegistry& Domains() const noexcept { return m_domains; }
    [[nodiscard]] const StringMap<systems::GeneEntry>& Genes() const noexcept { return m_genes; }
    [[nodiscard]] const StringMap<systems::MasterSpec>& Masters() const noexcept { return m_masters; }
    [[nodiscard]] const StringMap<CustomCharacterProto>& Characters() const noexcept { return m_characters; }
    [[nodiscard]] AudioCueRing& AudioCues() noexcept { return m_audio_cues; }
    [[nodiscard]] const AudioCueRing& AudioCues() const noexcept { return m_audio_cues; }
    [[nodiscard]] Opt<Vec2> CustomAreaSpawn(u32 area_index) const noexcept;
    [[nodiscard]] std::vector<u32> CustomAreaIndices() const;
    [[nodiscard]] std::vector<CustomAreaTrigger> TriggersForArea(u32 area_index) const;
    [[nodiscard]] const Str& LastMusicArea() const noexcept { return m_last_music_area; }
    [[nodiscard]] i32 LastMusicTrack() const noexcept { return m_last_music_track; }
    [[nodiscard]] StrView WeatherKind() const noexcept { return m_weather_kind; }
    [[nodiscard]] f32 WeatherIntensity() const noexcept { return m_weather_intensity; }

private:
    void RegisterFormulaPipelines();
    void RegisterEventBridge();
    void RegisterGameApi();
    void RegisterSessionGameApi();
    void RegisterPartyGameApi();
    void RegisterEconomyGameApi();
    void RegisterWorldGameApi();
    void MaterializeItems();
    void MaterializeAbilities();
    void MaterializeShops();
    void MaterializeCharacters();
    void MaterializeGenes();
    void MaterializeMasters();
    void MaterializeChapters();
    void MaterializeBosses();
    void MaterializeCustomAreas();
    void PublishAreaOverlay(u32 area_index, StrView id, StrView display_name, bool safe_zone, FieldMap&& map);
    void ForwardToScript(core::StrID name, Span<const std::pair<StrView, sim::LuauScalar>> fields);
    void EmitFromScript(core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate);
    [[nodiscard]] Opt<u32> ResolveAreaIndex(const sim::LuauScalar& arg) const;
    [[nodiscard]] bool WarpToArea(u32 area_index, Opt<Vec2> explicit_spawn, bool push_return);
    u32 RegisterCustomArea(StrView id, u32 width, u32 height, Vec2 spawn, StrView display_name, bool wall_border,
                           bool safe_zone = false, Opt<u32> explicit_index = {});
    void TriggerBattle(u32 slot, u32 area, bool scripted);
    [[nodiscard]] static core::StrID ResolveItemKey(const sim::LuauScalar& arg);
    [[nodiscard]] entt::entity ResolveActorEntity(Span<const sim::LuauScalar> args, usize index) const;
    [[nodiscard]] bool GetFlagBit(u64 flag_id) const noexcept;
    void SetFlagBit(u64 flag_id, bool value);

    sim::SimWorld& m_world;
    GameContext& m_ctx;
    const GameContent* m_base_content = nullptr;
    GameContent m_overlay_content{};
    sim::LuauHost m_host;
    RuntimeHooks m_hooks{};
    sim::ConnectionGroup m_event_subscriptions{};
    systems::DomainRegistry m_domains{};
    StringMap<systems::GeneEntry> m_genes{};
    StringMap<systems::MasterSpec> m_masters{};
    StringMap<CustomCharacterProto> m_characters{};
    StringMap<u32> m_item_numeric_ids{};
    ankerl::unordered_dense::map<u32, Vec2> m_custom_area_spawns{};
    ankerl::unordered_dense::map<u32, std::vector<CustomAreaTrigger>> m_custom_triggers{};
    AudioCueRing m_audio_cues{};
    Str m_last_music_area{};
    i32 m_last_music_track = 0;
    Str m_weather_kind{"clear"};
    f32 m_weather_intensity = 0.0f;
    static constexpr u32 kFirstCustomCharacterId = 100u;

    u32 m_next_character_id = kFirstCustomCharacterId;
    bool m_forwarding_from_script = false;
    bool m_seeded = false;
};

} // namespace bof3::scripting
