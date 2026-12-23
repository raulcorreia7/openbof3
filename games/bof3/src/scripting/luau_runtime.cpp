#include "luau_runtime.hpp"

#include <bof3/components.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace bof3::scripting {

using namespace core::literals;

namespace {

constexpr u32 kFirstCustomAreaIndex = 250u;
constexpr u32 kDefaultAreaTilePixels = 16u;
constexpr u32 kDefaultAtlasTilesPerAxis = 4u;
constexpr u32 kDefaultCustomAreaSize = 16u;
constexpr u32 kMaxCustomAreaSize = 256u;
constexpr usize kRgbaChannels = 4u;
constexpr u32 kAtlasBaseShade = 64u;
constexpr u32 kAtlasTileMulX = 37u;
constexpr u32 kAtlasTileMulY = 59u;
constexpr u32 kAtlasShadeMod = 128u;
constexpr u32 kAtlasGreenOffset = 16u;
constexpr u32 kAtlasBlueOffset = 24u;
constexpr usize kAtlasAlphaOffset = 3u;
constexpr u8 kOpaqueAlpha = 255u;
constexpr u32 kOpaqueWhiteArgb = 0xffffffffu;
constexpr f64 kDefaultCharMaxHp = 100.0;
constexpr f64 kDefaultCharMaxAp = 20.0;
constexpr f64 kDefaultCharStat = 10.0;
constexpr f64 kDefaultCharLuck = 5.0;
constexpr f64 kMinTriggerExtent = 0.1;
constexpr usize kWarpSpawnArgCount = 3u;
constexpr usize kWarpReturnArgCount = 4u;
constexpr u8 kWallCellCode = 0xf0u;
constexpr usize kBitsPerWord = 64u;
constexpr usize kDefaultHealPartyArgCount = 1u;
constexpr usize kMinRegisterAreaArgs = 1u;
constexpr usize kAreaWidthArg = 1u;
constexpr usize kAreaHeightArg = 2u;
constexpr usize kAreaSpawnXArg = 3u;
constexpr usize kAreaSpawnYArg = 4u;
constexpr usize kAreaNameArg = 5u;
constexpr usize kAreaWallArg = 6u;
constexpr usize kWeatherArgCount = 2u;
constexpr usize kBattleSlotArg = 0u;
constexpr usize kBattleAreaArg = 1u;
constexpr usize kBattleScriptedArg = 2u;
constexpr usize kVfsScriptCount = 4u;
constexpr std::array<StrView, 6u> kWeatherNames{{"clear", "rain", "snow", "fog", "sandstorm", "storm"}};
constexpr StrView kBaseSeedWriter = "base";

[[nodiscard]] Str JoinVfsPath(StrView prefix, StrView file) {
    while (!prefix.empty() && prefix.back() == '/') {
        prefix.remove_suffix(1u);
    }
    if (prefix.empty()) return Str{file};
    Str out;
    out.reserve(prefix.size() + 1u + file.size());
    out.append(prefix);
    out.push_back('/');
    out.append(file);
    return out;
}

[[nodiscard]] Expected<void, sim::LuauError> ReadOptionalVfsScript(struct openbof::HostServices::VFS vfs, StrView path,
                                                                   Str& out) {
    out.clear();
    const Str zpath{path};
    openbof::FileStat info{};
    if (!vfs.StatFile(zpath.c_str(), &info) || !info.exists || info.is_directory) {
        return {};
    }
    if (info.size > sim::kDefaultLuauMaxScriptBytes) {
        return std::unexpected(sim::LuauError{zpath + ": script exceeds VFS size limit"});
    }
    if (info.size == 0u) return {};
    Str buffer(static_cast<usize>(info.size), '\0');
    usize bytes_read = 0u;
    if (!vfs.ReadFile(zpath.c_str(), reinterpret_cast<u8*>(buffer.data()), buffer.size(), &bytes_read)) {
        return std::unexpected(sim::LuauError{zpath + ": failed to read script from VFS"});
    }
    buffer.resize(std::min(bytes_read, buffer.size()));
    out = std::move(buffer);
    return {};
}

[[nodiscard]] Opt<StrView> ParseWeatherName(const sim::LuauScalar& value) noexcept {
    if (const auto* text = std::get_if<Str>(&value)) {
        for (const StrView name : kWeatherNames) {
            if (name == *text) return name;
        }
        return {};
    }
    if (const auto* num = std::get_if<f64>(&value); num && std::isfinite(*num) && *num >= 0.0) {
        const auto idx = static_cast<usize>(std::llround(*num));
        if (idx < kWeatherNames.size()) return kWeatherNames[idx];
    }
    return {};
}

[[nodiscard]] f64 NumOr(const sim::PrototypeRecord& rec, StrView key, f64 fallback) noexcept {
    const auto it = rec.numbers.find(Str(key));
    return it != rec.numbers.end() ? it->second : fallback;
}

[[nodiscard]] Str StrOr(const sim::PrototypeRecord& rec, StrView key, StrView fallback = {}) {
    const auto it = rec.strings.find(Str(key));
    return it != rec.strings.end() ? it->second : Str(fallback);
}

[[nodiscard]] bool FlagOr(const sim::PrototypeRecord& rec, StrView key, bool fallback) noexcept {
    const auto it = rec.flags.find(Str(key));
    return it != rec.flags.end() ? it->second : fallback;
}

[[nodiscard]] Opt<u32> ParsePrefixedIndex(StrView id, StrView prefix) noexcept {
    if (!id.starts_with(prefix)) return {};
    const StrView tail = id.substr(prefix.size());
    if (tail.empty()) return {};
    u32 out = 0u;
    const auto [ptr, ec] = std::from_chars(tail.data(), tail.data() + tail.size(), out);
    if (ec != std::errc{} || ptr != tail.data() + tail.size()) return {};
    return out;
}

[[nodiscard]] Opt<f64> FindFieldNum(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* n = std::get_if<f64>(&v)) return *n;
        if (const auto* b = std::get_if<bool>(&v)) return *b ? 1.0 : 0.0;
    }
    return {};
}

[[nodiscard]] Opt<bool> FindFieldBool(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* b = std::get_if<bool>(&v)) return *b;
        if (const auto* n = std::get_if<f64>(&v)) return *n != 0.0;
    }
    return {};
}

[[nodiscard]] Opt<Str> FindFieldStr(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* s = std::get_if<Str>(&v)) return *s;
    }
    return {};
}

[[nodiscard]] entt::entity EntityFromField(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    const auto num = FindFieldNum(fields, key);
    if (!num || !std::isfinite(*num) || *num < 0.0) return entt::null;
    using Raw = decltype(entt::to_integral(entt::entity{}));
    return static_cast<entt::entity>(static_cast<Raw>(*num));
}

[[nodiscard]] Opt<GameMode> ParseModeName(StrView name) noexcept {
    for (u8 raw = 0u; raw <= static_cast<u8>(GameMode::Ending); ++raw) {
        const auto mode = static_cast<GameMode>(raw);
        if (name == ModeName(mode)) return mode;
    }
    return {};
}

[[nodiscard]] Opt<AudioCueKind> ParseAudioCue(StrView name) noexcept {
    for (usize i = 1u; i < kAudioCueTable.size(); ++i) {
        if (kAudioCueTable[i].name == name) return static_cast<AudioCueKind>(i);
    }
    return {};
}

[[nodiscard]] PlacementKind ParsePlacementKind(StrView kind) noexcept {
    if (kind == "actor" || kind == "npc") return PlacementKind::Actor;
    if (kind == "chest") return PlacementKind::Chest;
    if (kind == "warp" || kind == "portal") return PlacementKind::Warp;
    if (kind == "shop") return PlacementKind::Shop;
    if (kind == "inn") return PlacementKind::Inn;
    if (kind == "entrance") return PlacementKind::Entrance;
    if (kind == "gene") return PlacementKind::Gene;
    return PlacementKind::Decoration;
}

[[nodiscard]] f64 ScalarNum(const sim::LuauScalar& v, f64 fallback = 0.0) noexcept {
    if (const auto* n = std::get_if<f64>(&v)) return std::isfinite(*n) ? *n : fallback;
    return fallback;
}

[[nodiscard]] bool ScalarBool(const sim::LuauScalar& v, bool fallback = false) noexcept {
    if (const auto* b = std::get_if<bool>(&v)) return *b;
    if (const auto* n = std::get_if<f64>(&v)) return *n != 0.0;
    return fallback;
}

[[nodiscard]] Str ScalarStr(const sim::LuauScalar& v) {
    if (const auto* s = std::get_if<Str>(&v)) return *s;
    return {};
}

[[nodiscard]] sim::LuauScalar EntityScalar(entt::entity e) noexcept {
    return static_cast<f64>(entt::to_integral(e));
}

void BuildDefaultAtlas(FieldMap& map) {
    const u32 dim = kDefaultAreaTilePixels * kDefaultAtlasTilesPerAxis;
    map.atlas_width = dim;
    map.atlas_height = dim;
    map.atlas.resize(usize{dim} * usize{dim} * kRgbaChannels, byte{0});
    for (u32 y = 0u; y < dim; ++y) {
        for (u32 x = 0u; x < dim; ++x) {
            const u32 tx = x / kDefaultAreaTilePixels;
            const u32 ty = y / kDefaultAreaTilePixels;
            const usize off = (usize{y} * dim + x) * kRgbaChannels;
            const u8 shade =
                static_cast<u8>(kAtlasBaseShade + ((tx * kAtlasTileMulX + ty * kAtlasTileMulY) % kAtlasShadeMod));
            map.atlas[off + 0u] = byte{shade};
            map.atlas[off + 1u] = byte{static_cast<u8>(shade + kAtlasGreenOffset)};
            map.atlas[off + 2u] = byte{static_cast<u8>(shade + kAtlasBlueOffset)};
            map.atlas[off + kAtlasAlphaOffset] = byte{kOpaqueAlpha};
        }
    }
}

void CopyIdentityName(CharacterIdentity& ident, StrView name) noexcept {
    ident.name.fill('\0');
    const usize n = std::min(name.size(), CharacterIdentity::kNameCapacity - 1u);
    for (usize i = 0u; i < n; ++i) {
        ident.name[i] = name[i];
    }
}

void AppendBonusModifier(systems::GeneEntry& entry, const sim::PrototypeRecord& rec, StrView key,
                         systems::StatKind stat) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || it->second == 0.0) return;
    entry.modifiers.push_back(systems::StatModifier{
        .source_id = entry.gene_id,
        .owner = entt::null,
        .stat = stat,
        .op = systems::ModifierOp::Flat,
        .value = it->second,
    });
}

void AppendMasterBonus(systems::MasterSpec& spec, const sim::PrototypeRecord& rec, StrView key,
                       systems::StatKind stat) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end() || it->second == 0.0) return;
    spec.level_up_bonuses.push_back(systems::StatModifier{
        .source_id = spec.master_id,
        .owner = entt::null,
        .stat = stat,
        .op = systems::ModifierOp::Flat,
        .value = it->second,
    });
}

struct GuardReset {
    bool& flag;
    explicit GuardReset(bool& f) noexcept : flag(f) { flag = true; }
    ~GuardReset() { flag = false; }
};

} // namespace

LuauRuntime::LuauRuntime(sim::SimWorld& world, GameContext& ctx, const GameContent* base_content,
                         sim::LuauQuotas quotas)
    : m_world(world), m_ctx(ctx), m_base_content(base_content ? base_content : ctx.content), m_host(world, quotas) {
    if (m_base_content) {
        m_overlay_content = *m_base_content;
    }
    systems::RegisterStatReactors(m_world.Registry());
    RegisterFormulaPipelines();
    RegisterEventBridge();
    RegisterGameApi();
    SeedPrototypes();
}

LuauRuntime::~LuauRuntime() {
    m_host.SetScriptEventHook({});
    m_event_subscriptions.DisconnectAll();
}

void LuauRuntime::SetHooks(RuntimeHooks hooks) {
    m_hooks = std::move(hooks);
}

void LuauRuntime::RegisterFormulaPipelines() {
    for (const StrView name : kFormulaPipelines) {
        (void)m_world.Rules().GetOrCreate<sim::LuauRuleContext>(core::StrID{name});
    }
}

void LuauRuntime::ForwardToScript(core::StrID name, Span<const std::pair<StrView, sim::LuauScalar>> fields) {
    if (m_forwarding_from_script) return;
    m_host.DispatchEvent(name, fields);
}

void LuauRuntime::RegisterEventBridge() {
    auto& bus = m_world.EventsBus();

    m_event_subscriptions.Add(bus.Subscribe<ModeChanged>([this](const ModeChanged& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"from", Str{ModeName(ev.from)}},
            {"to", Str{ModeName(ev.to)}},
        };
        ForwardToScript("mode_changed"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<AreaRequested>([this](const AreaRequested& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"spawn_x", static_cast<f64>(ev.spawn.x)},
            {"spawn_y", static_cast<f64>(ev.spawn.y)},
            {"push_return", ev.push_return},
        };
        ForwardToScript("area_requested"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<AreaLoaded>([this](const AreaLoaded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"area_id", ev.area_id},
        };
        ForwardToScript("area_loaded"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<PortalEntered>([this](const PortalEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"target_area", static_cast<f64>(ev.target_area)},
            {"dest_x", static_cast<f64>(ev.destination.x)},
            {"dest_y", static_cast<f64>(ev.destination.y)},
            {"return_to_previous", ev.return_to_previous},
        };
        ForwardToScript("portal_entered"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<InteractionTriggered>([this](const InteractionTriggered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"target", EntityScalar(ev.target)},
            {"placement_id", static_cast<f64>(ev.placement_id)},
        };
        ForwardToScript("interaction_triggered"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<ChestOpened>([this](const ChestOpened& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"chest_id", static_cast<f64>(ev.chest_id)},
            {"item_proto_id", static_cast<f64>(ev.item_proto_id)},
            {"quantity", static_cast<f64>(ev.quantity)},
            {"money", static_cast<f64>(ev.money)},
        };
        ForwardToScript("chest_opened"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<DialogueStarted>([this](const DialogueStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"message_index", static_cast<f64>(ev.message_index)},
        };
        ForwardToScript("dialogue_started"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<DialogueFinished>([this](const DialogueFinished& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"message_index", static_cast<f64>(ev.message_index)},
            {"choice", static_cast<f64>(ev.choice)},
        };
        ForwardToScript("dialogue_finished"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<ChoicePicked>([this](const ChoicePicked& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"message_index", static_cast<f64>(ev.message_index)},
            {"choice", static_cast<f64>(ev.choice)},
        };
        ForwardToScript("choice_picked"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<BattleStarted>([this](const BattleStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"encounter_slot", static_cast<f64>(ev.encounter_slot)},
            {"scripted", ev.scripted},
            {"preemptive", ev.preemptive},
            {"ambush", ev.ambush},
        };
        ForwardToScript("battle_started"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<CommandCommitted>([this](const CommandCommitted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"action_kind", static_cast<f64>(std::to_underlying(ev.choice.kind))},
            {"action_id", static_cast<f64>(ev.choice.action_id)},
            {"target", EntityScalar(ev.choice.target)},
            {"target_all", ev.choice.target_all},
        };
        ForwardToScript("command_committed"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<TurnStarted>([this](const TurnStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"extra_turn", ev.extra_turn},
        };
        ForwardToScript("turn_started"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<ActionExecuted>([this](const ActionExecuted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"action_id", static_cast<f64>(ev.action_id)},
        };
        ForwardToScript("action_executed"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<SpellCast>([this](const SpellCast& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"caster", EntityScalar(ev.caster)},
            {"spell_id", static_cast<f64>(ev.spell_id)},
        };
        ForwardToScript("spell_cast"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<DamageDealt>([this](const DamageDealt& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"attacker", EntityScalar(ev.attacker)},
            {"defender", EntityScalar(ev.defender)},
            {"amount", static_cast<f64>(ev.amount)},
            {"critical", ev.critical},
            {"healed", ev.healed},
            {"missed", ev.missed},
        };
        ForwardToScript("damage_dealt"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<CombatantFainted>([this](const CombatantFainted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"is_ally", ev.is_ally},
        };
        ForwardToScript("combatant_fainted"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<DragonTransformed>([this](const DragonTransformed& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", EntityScalar(ev.actor)},
            {"form_id", static_cast<f64>(ev.form_id)},
            {"active", ev.active},
        };
        ForwardToScript("dragon_transformed"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<BossPhaseChanged>([this](const BossPhaseChanged& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"boss", EntityScalar(ev.boss)},
            {"previous", static_cast<f64>(ev.previous)},
            {"current", static_cast<f64>(ev.current)},
        };
        ForwardToScript("boss_phase_changed"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<BattleEnded>([this](const BattleEnded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"victory", ev.victory},
            {"escaped", ev.escaped},
            {"party_wiped", ev.party_wiped},
            {"xp", static_cast<f64>(ev.xp)},
            {"money", static_cast<f64>(ev.money)},
        };
        ForwardToScript("battle_ended"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<LevelGained>([this](const LevelGained& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"member", EntityScalar(ev.member)},
            {"new_level", static_cast<f64>(ev.new_level)},
        };
        ForwardToScript("level_gained"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<ShopOpened>([this](const ShopOpened& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"store_index", static_cast<f64>(ev.store_index)},
        };
        ForwardToScript("shop_opened"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<InnRested>([this](const InnRested& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"cost", static_cast<f64>(ev.cost)},
        };
        ForwardToScript("inn_rested"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<CampEntered>([this](const CampEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
        };
        ForwardToScript("camp_entered"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<WorldMapEntered>([this](const WorldMapEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"from_area", static_cast<f64>(ev.from_area)},
        };
        ForwardToScript("world_map_entered"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<FishHooked>([this](const FishHooked& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fish_id", static_cast<f64>(ev.fish_id)},
            {"spot_index", static_cast<f64>(ev.spot_index)},
        };
        ForwardToScript("fish_hooked"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<FishCaught>([this](const FishCaught& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fish_id", static_cast<f64>(ev.fish_id)},
            {"size_cm", static_cast<f64>(ev.size_cm)},
        };
        ForwardToScript("fish_caught"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<FairyAssigned>([this](const FairyAssigned& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fairy_id", static_cast<f64>(ev.fairy_id)},
            {"job", static_cast<f64>(ev.job)},
        };
        ForwardToScript("fairy_assigned"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<GameSaved>([this](const GameSaved& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"slot", static_cast<f64>(ev.slot)},
        };
        ForwardToScript("game_saved"_id, fields);
    }));
    m_event_subscriptions.Add(bus.Subscribe<GameLoaded>([this](const GameLoaded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"slot", static_cast<f64>(ev.slot)},
        };
        ForwardToScript("game_loaded"_id, fields);
    }));

    m_host.SetScriptEventHook([this](core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields,
                                     bool immediate) { EmitFromScript(name, fields, immediate); });
}

namespace {

template <class Event> void DispatchScriptEvent(sim::EventBus& bus, bool immediate, Event ev) {
    if (immediate) {
        bus.Trigger<Event>(std::move(ev));
    } else {
        bus.Emit<Event>(std::move(ev));
    }
}

[[nodiscard]] bool EmitFieldScriptEvent(sim::EventBus& bus, core::StrID name,
                                        Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "mode_changed"_id) {
        ModeChanged ev{};
        if (const auto s = FindFieldStr(fields, "from")) {
            if (const auto m = ParseModeName(*s)) ev.from = *m;
        }
        if (const auto s = FindFieldStr(fields, "to")) {
            if (const auto m = ParseModeName(*s)) ev.to = *m;
        }
        DispatchScriptEvent(bus, immediate, ev);
        return true;
    }
    if (name == "area_requested"_id) {
        DispatchScriptEvent(bus, immediate,
                            AreaRequested{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                {static_cast<f32>(FindFieldNum(fields, "spawn_x").value_or(0.0)),
                                 static_cast<f32>(FindFieldNum(fields, "spawn_y").value_or(0.0))},
                                FindFieldBool(fields, "push_return").value_or(false),
                            });
        return true;
    }
    if (name == "area_loaded"_id) {
        DispatchScriptEvent(bus, immediate,
                            AreaLoaded{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                FindFieldStr(fields, "area_id").value_or(Str{}),
                            });
        return true;
    }
    if (name == "portal_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            PortalEntered{
                                static_cast<u32>(FindFieldNum(fields, "target_area").value_or(0.0)),
                                {static_cast<f32>(FindFieldNum(fields, "dest_x").value_or(0.0)),
                                 static_cast<f32>(FindFieldNum(fields, "dest_y").value_or(0.0))},
                                FindFieldBool(fields, "return_to_previous").value_or(false),
                            });
        return true;
    }
    if (name == "interaction_triggered"_id) {
        DispatchScriptEvent(bus, immediate,
                            InteractionTriggered{
                                EntityFromField(fields, "actor"),
                                EntityFromField(fields, "target"),
                                static_cast<u32>(FindFieldNum(fields, "placement_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "chest_opened"_id) {
        DispatchScriptEvent(bus, immediate,
                            ChestOpened{
                                static_cast<u32>(FindFieldNum(fields, "chest_id").value_or(0.0)),
                                static_cast<u64>(FindFieldNum(fields, "item_proto_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "quantity").value_or(1.0)),
                                static_cast<u32>(FindFieldNum(fields, "money").value_or(0.0)),
                            });
        return true;
    }
    return false;
}

[[nodiscard]] bool EmitDialogueScriptEvent(sim::EventBus& bus, core::StrID name,
                                           Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "dialogue_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            DialogueStarted{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                            });
        return true;
    }
    if (name == "dialogue_finished"_id) {
        DispatchScriptEvent(bus, immediate,
                            DialogueFinished{
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                                static_cast<i32>(FindFieldNum(fields, "choice").value_or(-1.0)),
                            });
        return true;
    }
    if (name == "choice_picked"_id) {
        DispatchScriptEvent(bus, immediate,
                            ChoicePicked{
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                                static_cast<i32>(FindFieldNum(fields, "choice").value_or(0.0)),
                            });
        return true;
    }
    return false;
}

[[nodiscard]] bool EmitBattleScriptEvent(sim::EventBus& bus, core::StrID name,
                                         Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "battle_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            BattleStarted{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "encounter_slot").value_or(0.0)),
                                FindFieldBool(fields, "scripted").value_or(false),
                                FindFieldBool(fields, "preemptive").value_or(false),
                                FindFieldBool(fields, "ambush").value_or(false),
                            });
        return true;
    }
    if (name == "command_committed"_id) {
        CommandChoice choice{};
        choice.kind = static_cast<ActionKind>(static_cast<u8>(FindFieldNum(fields, "action_kind").value_or(0.0)));
        choice.action_id = static_cast<u32>(FindFieldNum(fields, "action_id").value_or(0.0));
        choice.target = EntityFromField(fields, "target");
        choice.target_all = FindFieldBool(fields, "target_all").value_or(false);
        DispatchScriptEvent(bus, immediate, CommandCommitted{EntityFromField(fields, "actor"), choice});
        return true;
    }
    if (name == "turn_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            TurnStarted{
                                EntityFromField(fields, "actor"),
                                FindFieldBool(fields, "extra_turn").value_or(false),
                            });
        return true;
    }
    if (name == "action_executed"_id) {
        DispatchScriptEvent(bus, immediate,
                            ActionExecuted{
                                EntityFromField(fields, "actor"),
                                static_cast<u32>(FindFieldNum(fields, "action_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "spell_cast"_id) {
        DispatchScriptEvent(bus, immediate,
                            SpellCast{
                                EntityFromField(fields, "caster"),
                                static_cast<u32>(FindFieldNum(fields, "spell_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "damage_dealt"_id) {
        DispatchScriptEvent(bus, immediate,
                            DamageDealt{
                                EntityFromField(fields, "attacker"),
                                EntityFromField(fields, "defender"),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "amount").value_or(0.0))),
                                FindFieldBool(fields, "critical").value_or(false),
                                FindFieldBool(fields, "healed").value_or(false),
                                FindFieldBool(fields, "missed").value_or(false),
                            });
        return true;
    }
    if (name == "combatant_fainted"_id) {
        DispatchScriptEvent(bus, immediate,
                            CombatantFainted{
                                EntityFromField(fields, "actor"),
                                FindFieldBool(fields, "is_ally").value_or(false),
                            });
        return true;
    }
    if (name == "dragon_transformed"_id) {
        DispatchScriptEvent(bus, immediate,
                            DragonTransformed{
                                EntityFromField(fields, "actor"),
                                static_cast<u32>(FindFieldNum(fields, "form_id").value_or(0.0)),
                                FindFieldBool(fields, "active").value_or(false),
                            });
        return true;
    }
    if (name == "boss_phase_changed"_id) {
        DispatchScriptEvent(bus, immediate,
                            BossPhaseChanged{
                                EntityFromField(fields, "boss"),
                                static_cast<u32>(FindFieldNum(fields, "previous").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "current").value_or(0.0)),
                            });
        return true;
    }
    if (name == "battle_ended"_id) {
        DispatchScriptEvent(bus, immediate,
                            BattleEnded{
                                FindFieldBool(fields, "victory").value_or(false),
                                FindFieldBool(fields, "escaped").value_or(false),
                                FindFieldBool(fields, "party_wiped").value_or(false),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "xp").value_or(0.0))),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "money").value_or(0.0))),
                            });
        return true;
    }
    return false;
}

void EmitActivityScriptEvent(sim::EventBus& bus, core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields,
                             bool immediate) {
    if (name == "level_gained"_id) {
        DispatchScriptEvent(bus, immediate,
                            LevelGained{
                                EntityFromField(fields, "member"),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "new_level").value_or(1.0))),
                            });
    } else if (name == "shop_opened"_id) {
        DispatchScriptEvent(bus, immediate,
                            ShopOpened{static_cast<u32>(FindFieldNum(fields, "store_index").value_or(0.0))});
    } else if (name == "inn_rested"_id) {
        DispatchScriptEvent(bus, immediate, InnRested{static_cast<u32>(FindFieldNum(fields, "cost").value_or(0.0))});
    } else if (name == "camp_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            CampEntered{static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0))});
    } else if (name == "world_map_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            WorldMapEntered{static_cast<u32>(FindFieldNum(fields, "from_area").value_or(0.0))});
    } else if (name == "fish_hooked"_id) {
        DispatchScriptEvent(bus, immediate,
                            FishHooked{
                                static_cast<u32>(FindFieldNum(fields, "fish_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "spot_index").value_or(0.0)),
                            });
    } else if (name == "fish_caught"_id) {
        DispatchScriptEvent(bus, immediate,
                            FishCaught{
                                static_cast<u32>(FindFieldNum(fields, "fish_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "size_cm").value_or(0.0)),
                            });
    } else if (name == "fairy_assigned"_id) {
        DispatchScriptEvent(bus, immediate,
                            FairyAssigned{
                                static_cast<u32>(FindFieldNum(fields, "fairy_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "job").value_or(0.0)),
                            });
    } else if (name == "game_saved"_id) {
        DispatchScriptEvent(bus, immediate, GameSaved{static_cast<u32>(FindFieldNum(fields, "slot").value_or(0.0))});
    } else if (name == "game_loaded"_id) {
        DispatchScriptEvent(bus, immediate, GameLoaded{static_cast<u32>(FindFieldNum(fields, "slot").value_or(0.0))});
    }
}

} // namespace

void LuauRuntime::EmitFromScript(core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    GuardReset guard{m_forwarding_from_script};
    auto& bus = m_world.EventsBus();
    if (EmitFieldScriptEvent(bus, name, fields, immediate)) return;
    if (EmitDialogueScriptEvent(bus, name, fields, immediate)) return;
    if (EmitBattleScriptEvent(bus, name, fields, immediate)) return;
    EmitActivityScriptEvent(bus, name, fields, immediate);
}

void LuauRuntime::SeedPrototypes() {
    auto& db = m_host.Prototypes();
    db.clear();
    if (!m_base_content) {
        m_seeded = true;
        return;
    }

    const GameContent& src = *m_base_content;
    for (const auto& cat : src.catalog.Categories()) {
        for (const auto& id : src.catalog.Ids(cat)) {
            if (const auto* rec = src.catalog.find(cat, id)) {
                db.Upsert(*rec, kBaseSeedWriter);
            }
        }
    }

    for (const auto& item : src.items) {
        sim::PrototypeRecord rec{};
        rec.category = "item";
        rec.id = "item_" + std::to_string(item.id);
        rec.numbers["num_id"] = static_cast<f64>(item.id);
        rec.numbers["category"] = static_cast<f64>(item.category);
        rec.numbers["price"] = static_cast<f64>(item.price);
        rec.numbers["pwr"] = static_cast<f64>(item.pwr);
        rec.numbers["def"] = static_cast<f64>(item.def);
        rec.numbers["agl"] = static_cast<f64>(item.agl);
        rec.numbers["intl"] = static_cast<f64>(item.intl);
        rec.numbers["slot"] = static_cast<f64>(item.slot);
        rec.numbers["eligible"] = static_cast<f64>(item.eligible);
        rec.numbers["effect"] = static_cast<f64>(item.effect);
        rec.numbers["magnitude"] = static_cast<f64>(item.magnitude);
        rec.numbers["elements"] = static_cast<f64>(item.elements);
        rec.numbers["flags"] = static_cast<f64>(item.flags);
        rec.strings["name"] = item.name;
        rec.strings["description"] = item.description;
        db.Upsert(std::move(rec), kBaseSeedWriter);
    }

    for (const auto& ab : src.abilities) {
        sim::PrototypeRecord rec{};
        rec.category = "ability";
        rec.id = "ability_" + std::to_string(ab.id);
        rec.numbers["num_id"] = static_cast<f64>(ab.id);
        rec.numbers["cost"] = static_cast<f64>(ab.cost);
        rec.numbers["power"] = static_cast<f64>(ab.power);
        rec.numbers["elements"] = static_cast<f64>(ab.elements);
        rec.numbers["ability_type"] = static_cast<f64>(ab.type);
        rec.numbers["flags"] = static_cast<f64>(ab.flags);
        rec.numbers["ability_flags"] = static_cast<f64>(ab.ability_flags);
        rec.strings["name"] = ab.name;
        rec.strings["description"] = ab.description;
        db.Upsert(std::move(rec), kBaseSeedWriter);
    }

    for (usize i = 0; i < src.stores.size(); ++i) {
        sim::PrototypeRecord rec{};
        rec.category = "shop";
        rec.id = "shop_" + std::to_string(i);
        rec.numbers["store_index"] = static_cast<f64>(i);
        rec.numbers["slot_count"] = static_cast<f64>(src.stores[i].slots.size());
        for (usize k = 0; k < src.stores[i].slots.size(); ++k) {
            rec.numbers["slot_" + std::to_string(k) + "_id"] = static_cast<f64>(src.stores[i].slots[k].first);
            rec.numbers["slot_" + std::to_string(k) + "_price"] = static_cast<f64>(src.stores[i].slots[k].second);
        }
        db.Upsert(std::move(rec), kBaseSeedWriter);
    }

    for (const auto& entry : src.area_manifest) {
        sim::PrototypeRecord rec{};
        rec.category = "area";
        rec.id = entry.area_id.empty() ? ("area_" + std::to_string(entry.index)) : entry.area_id;
        rec.numbers["index"] = static_cast<f64>(entry.index);
        rec.strings["area_id"] = entry.area_id;
        rec.strings["emi_path"] = entry.emi_path;
        db.Upsert(std::move(rec), kBaseSeedWriter);
    }

    m_seeded = true;
}

void LuauRuntime::MaterializeItems() {
    const auto& db = m_host.Prototypes();
    m_item_numeric_ids.clear();
    u32 next_id = 1u;
    for (const auto& item : m_overlay_content.items) {
        next_id = std::max(next_id, item.id + 1u);
        m_item_numeric_ids.insert_or_assign("item_" + std::to_string(item.id), item.id);
    }
    for (const auto& id : db.Ids("item")) {
        const auto* rec = db.find("item", id);
        if (!rec) continue;
        Opt<u32> num_id;
        if (const auto it = rec->numbers.find("num_id"); it != rec->numbers.end() && it->second >= 0.0) {
            num_id = static_cast<u32>(it->second);
        } else {
            num_id = ParsePrefixedIndex(id, "item_");
        }
        Item* target = nullptr;
        if (num_id) {
            for (auto& existing : m_overlay_content.items) {
                if (existing.id == *num_id) {
                    target = &existing;
                    break;
                }
            }
        }
        if (!target) {
            const u32 assigned = num_id.value_or(next_id++);
            next_id = std::max(next_id, assigned + 1u);
            Item created{};
            created.id = assigned;
            created.name = id;
            m_overlay_content.items.push_back(std::move(created));
            target = &m_overlay_content.items.back();
        }
        target->name = StrOr(*rec, "name", target->name);
        target->description = StrOr(*rec, "description", target->description);
        target->category = static_cast<u32>(NumOr(*rec, "category", target->category));
        target->price = static_cast<i32>(NumOr(*rec, "price", target->price));
        target->pwr = static_cast<i32>(NumOr(*rec, "pwr", target->pwr));
        target->def = static_cast<i32>(NumOr(*rec, "def", target->def));
        target->agl = static_cast<i32>(NumOr(*rec, "agl", target->agl));
        target->intl = static_cast<i32>(NumOr(*rec, "intl", target->intl));
        target->slot = static_cast<u32>(NumOr(*rec, "slot", target->slot));
        target->eligible = static_cast<u32>(NumOr(*rec, "eligible", target->eligible));
        target->effect = static_cast<u32>(NumOr(*rec, "effect", target->effect));
        target->magnitude = static_cast<u32>(NumOr(*rec, "magnitude", target->magnitude));
        target->elements = static_cast<u32>(NumOr(*rec, "elements", target->elements));
        target->flags = static_cast<u32>(NumOr(*rec, "flags", target->flags));
        m_item_numeric_ids.insert_or_assign(id, target->id);
    }
}

void LuauRuntime::MaterializeAbilities() {
    const auto& db = m_host.Prototypes();
    u32 next_id = 1u;
    for (const auto& ab : m_overlay_content.abilities) {
        next_id = std::max(next_id, ab.id + 1u);
    }
    const auto apply_category = [&](StrView category) {
        for (const auto& id : db.Ids(category)) {
            const auto* rec = db.find(category, id);
            if (!rec) continue;
            Opt<u32> num_id;
            if (const auto it = rec->numbers.find("num_id"); it != rec->numbers.end() && it->second >= 0.0) {
                num_id = static_cast<u32>(it->second);
            } else {
                num_id = ParsePrefixedIndex(id, "ability_");
            }
            Ability* target = nullptr;
            if (num_id) {
                for (auto& existing : m_overlay_content.abilities) {
                    if (existing.id == *num_id) {
                        target = &existing;
                        break;
                    }
                }
            }
            if (!target) {
                const u32 assigned = num_id.value_or(next_id++);
                next_id = std::max(next_id, assigned + 1u);
                Ability created{};
                created.id = assigned;
                created.name = id;
                m_overlay_content.abilities.push_back(std::move(created));
                target = &m_overlay_content.abilities.back();
            }
            target->name = StrOr(*rec, "name", target->name);
            target->description = StrOr(*rec, "description", target->description);
            target->cost = static_cast<u32>(NumOr(*rec, "cost", target->cost));
            target->power = static_cast<u32>(NumOr(*rec, "power", target->power));
            target->elements = static_cast<u32>(NumOr(*rec, "elements", target->elements));
            target->type = static_cast<u32>(NumOr(*rec, "ability_type", target->type));
            target->flags = static_cast<u32>(NumOr(*rec, "flags", target->flags));
            target->ability_flags = static_cast<u32>(NumOr(*rec, "ability_flags", target->ability_flags));
            m_domains.RegisterMagic(systems::MagicEntry{
                .id = systems::MagicId{id},
                .key = id,
                .display_name = target->name,
                .data_script = StrOr(*rec, "script"),
            });
        }
    };
    apply_category("ability");
    apply_category("spell");
}

void LuauRuntime::MaterializeShops() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("shop")) {
        const auto* rec = db.find("shop", id);
        if (!rec) continue;
        usize index = m_overlay_content.stores.size();
        if (const auto it = rec->numbers.find("store_index"); it != rec->numbers.end() && it->second >= 0.0) {
            index = static_cast<usize>(it->second);
        } else if (const auto parsed = ParsePrefixedIndex(id, "shop_")) {
            index = *parsed;
        }
        if (index >= m_overlay_content.stores.size()) {
            m_overlay_content.stores.resize(index + 1u);
        }
        Shop& shop = m_overlay_content.stores[index];
        const usize slot_count = static_cast<usize>(std::max(0.0, NumOr(*rec, "slot_count", 0.0)));
        if (slot_count > 0u) {
            shop.slots.clear();
            shop.slots.reserve(slot_count);
            for (usize k = 0; k < slot_count; ++k) {
                const Str prefix = "slot_" + std::to_string(k);
                const u32 item_id = static_cast<u32>(NumOr(*rec, prefix + "_id", 0.0));
                const u32 price = static_cast<u32>(NumOr(*rec, prefix + "_price", 0.0));
                shop.slots.emplace_back(item_id, price);
            }
        }
    }
}

void LuauRuntime::MaterializeCharacters() {
    m_characters.clear();
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("character")) {
        const auto* rec = db.find("character", id);
        if (!rec) continue;
        const u32 char_id = static_cast<u32>(NumOr(*rec, "character_id", m_next_character_id++));
        m_next_character_id = std::max(m_next_character_id, char_id + 1u);
        m_characters.insert_or_assign(
            id, CustomCharacterProto{
                    .id = id,
                    .name = StrOr(*rec, "name", id),
                    .character_id = char_id,
                    .age_stage = static_cast<u8>(NumOr(*rec, "age_stage", 0.0)),
                    .level = static_cast<i64>(NumOr(*rec, "level", 1.0)),
                    .max_hp = static_cast<i64>(NumOr(*rec, "max_hp", kDefaultCharMaxHp)),
                    .max_ap = static_cast<i64>(NumOr(*rec, "max_ap", kDefaultCharMaxAp)),
                    .power = static_cast<i64>(NumOr(*rec, "power", kDefaultCharStat)),
                    .defense = static_cast<i64>(NumOr(*rec, "defense", kDefaultCharStat)),
                    .agility = static_cast<i64>(NumOr(*rec, "agility", kDefaultCharStat)),
                    .intelligence = static_cast<i64>(NumOr(*rec, "intelligence", kDefaultCharStat)),
                    .luck = static_cast<i64>(NumOr(*rec, "luck", kDefaultCharLuck)),
                });
    }
}

void LuauRuntime::MaterializeGenes() {
    m_genes.clear();
    const auto& db = m_host.Prototypes();
    const auto apply_category = [&](StrView category) {
        for (const auto& id : db.Ids(category)) {
            const auto* rec = db.find(category, id);
            if (!rec) continue;
            systems::GeneEntry entry{};
            entry.gene_id = core::StrID{id};
            entry.name = StrOr(*rec, "name", id);
            entry.unlocked = FlagOr(*rec, "unlocked", true);
            AppendBonusModifier(entry, *rec, "max_hp_bonus", systems::StatKind::MaxHp);
            AppendBonusModifier(entry, *rec, "max_ap_bonus", systems::StatKind::MaxAp);
            AppendBonusModifier(entry, *rec, "power_bonus", systems::StatKind::Power);
            AppendBonusModifier(entry, *rec, "defense_bonus", systems::StatKind::Defense);
            AppendBonusModifier(entry, *rec, "agility_bonus", systems::StatKind::Agility);
            AppendBonusModifier(entry, *rec, "intelligence_bonus", systems::StatKind::Intelligence);
            AppendBonusModifier(entry, *rec, "luck_bonus", systems::StatKind::Luck);
            m_genes.insert_or_assign(id, std::move(entry));
        }
    };
    apply_category("dragon_gene");
    apply_category("gene");
}

void LuauRuntime::MaterializeMasters() {
    m_masters.clear();
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("master")) {
        const auto* rec = db.find("master", id);
        if (!rec) continue;
        systems::MasterSpec spec{};
        spec.master_id = core::StrID{id};
        spec.name = StrOr(*rec, "name", id);
        AppendMasterBonus(spec, *rec, "max_hp_bonus", systems::StatKind::MaxHp);
        AppendMasterBonus(spec, *rec, "max_ap_bonus", systems::StatKind::MaxAp);
        AppendMasterBonus(spec, *rec, "power_bonus", systems::StatKind::Power);
        AppendMasterBonus(spec, *rec, "defense_bonus", systems::StatKind::Defense);
        AppendMasterBonus(spec, *rec, "agility_bonus", systems::StatKind::Agility);
        AppendMasterBonus(spec, *rec, "intelligence_bonus", systems::StatKind::Intelligence);
        AppendMasterBonus(spec, *rec, "luck_bonus", systems::StatKind::Luck);
        const Str lesson_skill = StrOr(*rec, "lesson_skill");
        if (!lesson_skill.empty()) {
            spec.lessons.push_back(systems::MasterLesson{
                .levels_required = static_cast<i64>(NumOr(*rec, "lesson_levels", 1.0)),
                .skill_id = core::StrID{lesson_skill},
            });
        }
        m_masters.insert_or_assign(id, std::move(spec));
    }
}

void LuauRuntime::MaterializeChapters() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("chapter")) {
        const auto* rec = db.find("chapter", id);
        if (!rec) continue;
        const Str entry_area = StrOr(*rec, "entry_area");
        m_domains.RegisterChapter(systems::ChapterEntry{
            .id = systems::ChapterId{id},
            .key = id,
            .display_name = StrOr(*rec, "name", id),
            .data_script = StrOr(*rec, "script"),
            .entry_area = entry_area.empty() ? systems::AreaId{} : systems::AreaId{entry_area},
        });
    }
}

void LuauRuntime::MaterializeBosses() {
    const auto& db = m_host.Prototypes();
    for (const auto& id : db.Ids("boss")) {
        const auto* rec = db.find("boss", id);
        if (!rec) continue;
        m_domains.RegisterBoss(systems::BossEntry{
            .id = systems::BossId{id},
            .key = id,
            .display_name = StrOr(*rec, "name", id),
            .data_script = StrOr(*rec, "script"),
            .base_level = static_cast<i64>(NumOr(*rec, "base_level", 1.0)),
        });
    }
}

namespace {

[[nodiscard]] FieldMap InitFlatAreaMap(StrView id, StrView display_name, u32 width, u32 height) {
    const usize cells = usize{width} * usize{height};
    FieldMap map{};
    map.area_id = Str{id};
    map.display_name = display_name.empty() ? Str{id} : Str{display_name};
    map.width = width;
    map.height = height;
    map.decoded_cell_count = static_cast<u32>(cells);
    map.tiles.assign(cells, 0u);
    map.corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    map.lifted_corner_heights.assign(cells, {0.0f, 0.0f, 0.0f, 0.0f});
    map.cell_flags.assign(cells, CellFlags::None);
    map.grid.assign(cells, 0u);
    map.colors.assign(cells, kOpaqueWhiteArgb);
    BuildDefaultAtlas(map);
    return map;
}

void ApplyWallBorder(FieldMap& map) {
    const u32 w = map.width;
    const u32 h = map.height;
    for (u32 y = 0u; y < h; ++y) {
        for (u32 x = 0u; x < w; ++x) {
            const bool edge = (x == 0u || y == 0u || x + 1u == w || y + 1u == h);
            if (!edge) continue;
            const usize idx = usize{y} * w + x;
            map.tiles[idx] = kWallCellCode;
            map.cell_flags[idx] = DecodeCellCodeFlags(kWallCellCode);
        }
    }
}

void ApplyAreaFloorTiles(FieldMap& map, const sim::PrototypeRecord& rec) {
    const u32 floor_x = static_cast<u32>(std::max(0.0, NumOr(rec, "floor_tile_x", 0.0)));
    const u32 floor_y = static_cast<u32>(std::max(0.0, NumOr(rec, "floor_tile_y", 0.0)));
    const u32 alt_x = static_cast<u32>(std::max(0.0, NumOr(rec, "floor_alt_tile_x", floor_x)));
    const u32 alt_y = static_cast<u32>(std::max(0.0, NumOr(rec, "floor_alt_tile_y", floor_y)));
    const u32 cols = kDefaultAtlasTilesPerAxis;
    for (u32 y = 0u; y < map.height; ++y) {
        for (u32 x = 0u; x < map.width; ++x) {
            const bool alt = ((x + y) & 1u) != 0u;
            const u32 tx = (alt ? alt_x : floor_x) % cols;
            const u32 ty = (alt ? alt_y : floor_y) % cols;
            map.grid[usize{y} * map.width + x] = static_cast<u16>(ty * cols + tx);
        }
    }
}

void ApplyRegionCellHeight(std::array<f32, kQuadCornerCount>& cell, StrView ramp_dir, i32 dx, i32 dy, i32 rw, i32 rh,
                           f32 h_start, f32 h_end, bool has_height, f32 flat_h) noexcept {
    if (ramp_dir == "north" || ramp_dir == "south") {
        const f32 t0 = static_cast<f32>(dy) / static_cast<f32>(rh);
        const f32 t1 = static_cast<f32>(dy + 1) / static_cast<f32>(rh);
        const f32 a = (ramp_dir == "south") ? (h_start + (h_end - h_start) * t0) : (h_end + (h_start - h_end) * t0);
        const f32 b = (ramp_dir == "south") ? (h_start + (h_end - h_start) * t1) : (h_end + (h_start - h_end) * t1);
        cell = {a, a, b, b};
    } else if (ramp_dir == "east" || ramp_dir == "west") {
        const f32 t0 = static_cast<f32>(dx) / static_cast<f32>(rw);
        const f32 t1 = static_cast<f32>(dx + 1) / static_cast<f32>(rw);
        const f32 a = (ramp_dir == "east") ? (h_start + (h_end - h_start) * t0) : (h_end + (h_start - h_end) * t0);
        const f32 b = (ramp_dir == "east") ? (h_start + (h_end - h_start) * t1) : (h_end + (h_start - h_end) * t1);
        cell = {a, b, a, b};
    } else if (has_height) {
        cell = {flat_h, flat_h, flat_h, flat_h};
    }
}

void ApplyAreaRegion(FieldMap& map, const sim::PrototypeRecord& reg) {
    const u32 cols = kDefaultAtlasTilesPerAxis;
    const i32 rx = static_cast<i32>(NumOr(reg, "x", 0.0));
    const i32 ry = static_cast<i32>(NumOr(reg, "y", 0.0));
    const i32 rw = static_cast<i32>(std::max(1.0, NumOr(reg, "w", 1.0)));
    const i32 rh = static_cast<i32>(std::max(1.0, NumOr(reg, "h", 1.0)));
    const u8 code = static_cast<u8>(std::clamp(NumOr(reg, "cell_code", 0.0), 0.0, static_cast<f64>(kOpaqueAlpha)));
    const bool has_code = reg.numbers.contains("cell_code");
    const bool has_height = reg.numbers.contains("height");
    const f32 flat_h = static_cast<f32>(NumOr(reg, "height", 0.0));
    const Str ramp_dir = StrOr(reg, "ramp_dir", "none");
    const f32 h_start = static_cast<f32>(NumOr(reg, "height_start", flat_h));
    const f32 h_end = static_cast<f32>(NumOr(reg, "height_end", flat_h));
    const bool has_tile = reg.numbers.contains("tile_x") || reg.numbers.contains("tile_y");
    const u32 tile_x = static_cast<u32>(std::max(0.0, NumOr(reg, "tile_x", 0.0))) % cols;
    const u32 tile_y = static_cast<u32>(std::max(0.0, NumOr(reg, "tile_y", 0.0))) % cols;

    for (i32 dy = 0; dy < rh; ++dy) {
        for (i32 dx = 0; dx < rw; ++dx) {
            const i32 px = rx + dx;
            const i32 py = ry + dy;
            if (px < 0 || py < 0 || std::cmp_greater_equal(px, map.width) || std::cmp_greater_equal(py, map.height)) {
                continue;
            }
            const usize idx = usize{static_cast<u32>(py)} * map.width + static_cast<u32>(px);
            if (has_code) {
                map.tiles[idx] = code;
                map.cell_flags[idx] = DecodeCellCodeFlags(code);
            }
            if (has_tile) map.grid[idx] = static_cast<u16>(tile_y * cols + tile_x);
            ApplyRegionCellHeight(map.corner_heights[idx], ramp_dir, dx, dy, rw, rh, h_start, h_end, has_height,
                                  flat_h);
        }
    }
}

void ApplyAreaRegions(FieldMap& map, const sim::PrototypeDb& db, Span<const Str> region_ids, StrView area_id) {
    std::vector<const sim::PrototypeRecord*> regions;
    for (const auto& rid : region_ids) {
        const auto* reg = db.find("custom_area_region", rid);
        if (reg && StrOr(*reg, "area") == area_id) regions.push_back(reg);
    }
    std::ranges::sort(regions, [](const sim::PrototypeRecord* a, const sim::PrototypeRecord* b) {
        const f64 oa = NumOr(*a, "order", 0.0);
        const f64 ob = NumOr(*b, "order", 0.0);
        return oa != ob ? oa < ob : a->id < b->id;
    });
    for (const auto* reg : regions) ApplyAreaRegion(map, *reg);
}

void ApplyAreaEntities(FieldMap& map, const sim::PrototypeDb& db, Span<const Str> entity_ids, StrView area_id) {
    u32 placement_id = 1u;
    for (const auto& eid : entity_ids) {
        const auto* ent = db.find("custom_area_entity", eid);
        if (!ent || StrOr(*ent, "area") != area_id) continue;
        Placement p{};
        p.id = placement_id++;
        p.kind = ParsePlacementKind(StrOr(*ent, "kind", "decoration"));
        p.position = {static_cast<f32>(NumOr(*ent, "x", 0.0)), static_cast<f32>(NumOr(*ent, "y", 0.0))};
        p.destination = {static_cast<f32>(NumOr(*ent, "target_x", 0.0)),
                         static_cast<f32>(NumOr(*ent, "target_y", 0.0))};
        p.value = static_cast<u32>(NumOr(*ent, "value", 0.0));
        p.sprite = static_cast<u32>(NumOr(*ent, "character_sprite", 0.0));
        p.paces = FlagOr(*ent, "pace", false);
        const Str dialogue = StrOr(*ent, "dialogue");
        if (!dialogue.empty()) {
            p.message_index = map.messages.size();
            map.messages.push_back(dialogue);
        }
        const Str target_kind = StrOr(*ent, "target_kind");
        if (!target_kind.empty()) p.item_proto_id = core::StrID{target_kind}.hash;
        map.placements.push_back(std::move(p));
    }
}

void ApplyAreaTriggers(std::vector<CustomAreaTrigger>& triggers, u32 area_index, const sim::PrototypeDb& db,
                       Span<const Str> trigger_ids, StrView area_id) {
    for (const auto& tid : trigger_ids) {
        const auto* tr = db.find("custom_area_trigger", tid);
        if (!tr || StrOr(*tr, "area") != area_id) continue;
        CustomAreaTrigger entry{};
        entry.id = tid;
        entry.area_index = area_index;
        entry.origin = {static_cast<f32>(NumOr(*tr, "x", 0.0)), static_cast<f32>(NumOr(*tr, "y", 0.0))};
        entry.size = {static_cast<f32>(std::max(kMinTriggerExtent, NumOr(*tr, "w", 1.0))),
                      static_cast<f32>(std::max(kMinTriggerExtent, NumOr(*tr, "h", 1.0)))};
        entry.once = FlagOr(*tr, "once", false);
        entry.banner = StrOr(*tr, "banner");
        entry.event_name = StrOr(*tr, "event");
        entry.payload = NumOr(*tr, "payload", 0.0);
        entry.warp_area = StrOr(*tr, "warp_area");
        if (tr->numbers.contains("warp_x") || tr->numbers.contains("warp_y")) {
            entry.warp_pos =
                Vec2{static_cast<f32>(NumOr(*tr, "warp_x", 0.0)), static_cast<f32>(NumOr(*tr, "warp_y", 0.0))};
        }
        triggers.push_back(std::move(entry));
    }
}

[[nodiscard]] u32 PickCustomAreaIndex(const sim::PrototypeRecord& rec, u32& next_index) noexcept {
    u32 area_index = next_index;
    if (const auto it = rec.numbers.find("index"); it != rec.numbers.end() && it->second >= 0.0) {
        area_index = static_cast<u32>(it->second);
    } else if (const auto ait = rec.numbers.find("area_index"); ait != rec.numbers.end() && ait->second >= 0.0) {
        area_index = static_cast<u32>(ait->second);
    } else {
        ++next_index;
    }
    next_index = std::max(next_index, area_index + 1u);
    return area_index;
}

} // namespace

void LuauRuntime::PublishAreaOverlay(u32 area_index, StrView id, StrView display_name, bool safe_zone, FieldMap&& map) {
    if (area_index >= m_overlay_content.areas.size()) {
        m_overlay_content.areas.resize(usize{area_index} + 1u);
    }
    m_overlay_content.areas[area_index] = std::move(map);
    auto manifest_it = std::ranges::find_if(
        m_overlay_content.area_manifest, [&](const AreaEntry& e) { return e.index == area_index || e.area_id == id; });
    if (manifest_it != m_overlay_content.area_manifest.end()) {
        manifest_it->area_id = Str{id};
        manifest_it->index = area_index;
    } else {
        m_overlay_content.area_manifest.push_back(AreaEntry{Str{id}, "", area_index});
    }
    m_domains.RegisterArea(systems::AreaEntry{
        .id = systems::AreaId{Str{id}},
        .world = {},
        .key = Str{id},
        .display_name = display_name.empty() ? Str{id} : Str{display_name},
        .data_script = {},
        .bgm_id = {},
        .safe_zone = safe_zone,
    });
}

void LuauRuntime::MaterializeCustomAreas() {
    m_custom_area_spawns.clear();
    m_custom_triggers.clear();
    const auto& db = m_host.Prototypes();
    const auto area_ids = db.Ids("custom_area");
    if (area_ids.empty()) return;

    u32 next_index = kFirstCustomAreaIndex;
    for (const auto& entry : m_overlay_content.area_manifest) next_index = std::max(next_index, entry.index + 1u);

    const auto region_ids = db.Ids("custom_area_region");
    const auto entity_ids = db.Ids("custom_area_entity");
    const auto trigger_ids = db.Ids("custom_area_trigger");

    for (const auto& id : area_ids) {
        const auto* rec = db.find("custom_area", id);
        if (!rec) continue;
        const u32 area_index = PickCustomAreaIndex(*rec, next_index);
        const auto width = static_cast<u32>(
            std::clamp(NumOr(*rec, "width", kDefaultCustomAreaSize), 1.0, static_cast<f64>(kMaxCustomAreaSize)));
        const auto height = static_cast<u32>(
            std::clamp(NumOr(*rec, "height", kDefaultCustomAreaSize), 1.0, static_cast<f64>(kMaxCustomAreaSize)));
        const Str display_name = StrOr(*rec, "name", id);
        FieldMap map = InitFlatAreaMap(id, display_name, width, height);
        ApplyAreaFloorTiles(map, *rec);
        if (FlagOr(*rec, "wall_border", false)) ApplyWallBorder(map);
        ApplyAreaRegions(map, db, region_ids, id);
        ApplyAreaEntities(map, db, entity_ids, id);
        ApplyAreaTriggers(m_custom_triggers[area_index], area_index, db, trigger_ids, id);

        const Vec2 spawn{static_cast<f32>(NumOr(*rec, "spawn_x", static_cast<f64>(width) * 0.5)),
                         static_cast<f32>(NumOr(*rec, "spawn_y", static_cast<f64>(height) * 0.5))};
        m_custom_area_spawns.insert_or_assign(area_index, spawn);
        PublishAreaOverlay(area_index, id, display_name, FlagOr(*rec, "safe_zone", false), std::move(map));
        if (const Str bgm_area = StrOr(*rec, "bgm_area"); !bgm_area.empty()) {
            m_domains.RegisterArea(systems::AreaEntry{
                .id = systems::AreaId{id},
                .world = {},
                .key = id,
                .display_name = display_name,
                .data_script = {},
                .bgm_id = core::StrID{bgm_area},
                .safe_zone = FlagOr(*rec, "safe_zone", false),
            });
        }
    }
}

void LuauRuntime::MaterializePrototypes() {
    if (m_base_content) {
        m_overlay_content.items = m_base_content->items;
        m_overlay_content.abilities = m_base_content->abilities;
        m_overlay_content.stores = m_base_content->stores;
        m_overlay_content.area_manifest = m_base_content->area_manifest;
        m_overlay_content.areas = m_base_content->areas;
        m_overlay_content.area_source = m_base_content->area_source;
        m_overlay_content.load_area_fn = m_base_content->load_area_fn;
        m_overlay_content.area_source_ctx = m_base_content->area_source_ctx;
    }
    m_overlay_content.catalog = m_host.Prototypes();
    MaterializeItems();
    MaterializeAbilities();
    MaterializeShops();
    MaterializeCharacters();
    MaterializeGenes();
    MaterializeMasters();
    MaterializeChapters();
    MaterializeBosses();
    MaterializeCustomAreas();
    m_overlay_content.catalog.Freeze();
    m_ctx.areas.Clear();
    m_ctx.content = &m_overlay_content;
}

Expected<void, sim::LuauError> LuauRuntime::LoadMods(Span<const sim::ModScriptSet> ordered_mods,
                                                     const sim::ControlActivation& activation) {
    if (!m_seeded) SeedPrototypes();
    if (auto s1 = m_host.RunStage1Data(ordered_mods); !s1) return s1;
    MaterializePrototypes();
    return m_host.RunStage2Control(ordered_mods, activation);
}

Expected<void, sim::LuauError> LuauRuntime::LoadPackFromVFS(struct openbof::HostServices::VFS vfs, StrView pack_id,
                                                            StrView pack_prefix,
                                                            const sim::ControlActivation& activation) {
    if (!vfs.Available()) {
        return std::unexpected(sim::LuauError{"VFS service unavailable"});
    }
    if (pack_id.empty()) {
        return std::unexpected(sim::LuauError{"pack_id must be non-empty"});
    }
    sim::ModScriptSet pack{};
    pack.mod_id = Str{pack_id};
    const std::array<std::pair<StrView, Str*>, kVfsScriptCount> stages{{
        {"data.luau", &pack.data_luau},
        {"data-updates.luau", &pack.data_updates_luau},
        {"data-final-fixes.luau", &pack.data_final_fixes_luau},
        {"control.luau", &pack.control_luau},
    }};
    for (const auto& [filename, dst] : stages) {
        if (auto res = ReadOptionalVfsScript(vfs, JoinVfsPath(pack_prefix, filename), *dst); !res) {
            return res;
        }
    }
    if (pack.data_luau.empty() && pack.data_updates_luau.empty() && pack.data_final_fixes_luau.empty() &&
        pack.control_luau.empty()) {
        return {};
    }
    return LoadMods(Span<const sim::ModScriptSet>{&pack, 1u}, activation);
}

Expected<void, sim::LuauError> LuauRuntime::ReloadMod(StrView mod_id, StrView new_control_source) {
    return m_host.ReloadMod(mod_id, new_control_source);
}

std::pair<f64, bool> LuauRuntime::EvaluateRule(core::StrID pipeline, f64 value, StrView tag,
                                               Span<const std::pair<StrView, f64>> params) {
    auto* pipe = m_world.Rules().find<sim::LuauRuleContext>(pipeline);
    if (pipe == nullptr || pipe->size() == 0u || pipe->Dispatching()) {
        return {value, false};
    }
    sim::LuauRuleContext ctx{value, Str(tag), {}};
    if (!params.empty()) ctx.params.reserve(params.size());
    for (const auto& [k, v] : params) {
        ctx.params.insert_or_assign(Str(k), v);
    }
    const bool completed = pipe->Execute(ctx);
    return {std::isfinite(ctx.value) ? ctx.value : value, !completed};
}

usize LuauRuntime::StepCustomTriggers(u32 area_index, Vec2 position) {
    const auto it = m_custom_triggers.find(area_index);
    if (it == m_custom_triggers.end()) return 0u;
    usize fired = 0u;
    for (auto& tr : it->second) {
        if (tr.once && tr.fired) continue;
        const bool inside = position.x >= tr.origin.x && position.y >= tr.origin.y &&
                            position.x < tr.origin.x + tr.size.x && position.y < tr.origin.y + tr.size.y;
        if (!inside) continue;
        tr.fired = true;
        ++fired;
        if (!tr.banner.empty()) {
            m_ctx.session.status_banner = tr.banner;
            if (m_hooks.on_notify) m_hooks.on_notify(tr.banner);
        }
        if (!tr.event_name.empty()) {
            const std::pair<StrView, sim::LuauScalar> fields[]{
                {"area_index", static_cast<f64>(area_index)},
                {"payload", tr.payload},
                {"trigger_id", tr.id},
            };
            m_host.DispatchEvent(core::StrID{tr.event_name}, fields);
        }
        if (!tr.warp_area.empty()) {
            if (const auto target = m_overlay_content.FindAreaIndex(tr.warp_area)) {
                (void)WarpToArea(*target, tr.warp_pos, false);
            }
        }
    }
    return fired;
}

void LuauRuntime::PersistModSaves() {
    m_host.PersistModSaves();
}

void LuauRuntime::RestoreModSaves() {
    m_host.RestoreModSaves();
}

Opt<Vec2> LuauRuntime::CustomAreaSpawn(u32 area_index) const noexcept {
    const auto it = m_custom_area_spawns.find(area_index);
    return it != m_custom_area_spawns.end() ? Opt<Vec2>{it->second} : Opt<Vec2>{};
}

std::vector<u32> LuauRuntime::CustomAreaIndices() const {
    std::vector<u32> indices;
    indices.reserve(m_custom_area_spawns.size());
    for (const auto& [area_index, _] : m_custom_area_spawns) {
        indices.push_back(area_index);
    }
    std::ranges::sort(indices);
    return indices;
}

u32 LuauRuntime::RegisterCustomArea(StrView id, u32 width, u32 height, Vec2 spawn, StrView display_name,
                                    bool wall_border, bool safe_zone, Opt<u32> explicit_index) {
    u32 area_index = kFirstCustomAreaIndex;
    if (explicit_index) {
        area_index = *explicit_index;
    } else if (const auto existing = m_overlay_content.FindAreaIndex(id)) {
        area_index = *existing;
    } else {
        for (const auto& entry : m_overlay_content.area_manifest) area_index = std::max(area_index, entry.index + 1u);
        for (const auto& [registered_idx, _] : m_custom_area_spawns) {
            area_index = std::max(area_index, registered_idx + 1u);
        }
    }

    const u32 clamped_w = std::clamp(width, 1u, kMaxCustomAreaSize);
    const u32 clamped_h = std::clamp(height, 1u, kMaxCustomAreaSize);
    FieldMap map = InitFlatAreaMap(id, display_name, clamped_w, clamped_h);
    if (wall_border) ApplyWallBorder(map);
    m_custom_area_spawns.insert_or_assign(area_index, spawn);
    PublishAreaOverlay(area_index, id, display_name, safe_zone, std::move(map));
    m_ctx.areas.Clear();
    m_ctx.content = &m_overlay_content;
    return area_index;
}

void LuauRuntime::TriggerBattle(u32 slot, u32 area, bool scripted) {
    if (m_hooks.on_start_battle) m_hooks.on_start_battle(area, slot, scripted);
    m_world.EventsBus().Emit<BattleStarted>(BattleStarted{area, slot, scripted, false, false});
}

std::vector<CustomAreaTrigger> LuauRuntime::TriggersForArea(u32 area_index) const {
    const auto it = m_custom_triggers.find(area_index);
    return it != m_custom_triggers.end() ? it->second : std::vector<CustomAreaTrigger>{};
}

Opt<u32> LuauRuntime::ResolveAreaIndex(const sim::LuauScalar& arg) const {
    if (const auto* num = std::get_if<f64>(&arg)) {
        if (!std::isfinite(*num) || *num < 0.0) return {};
        return static_cast<u32>(*num);
    }
    if (const auto* name = std::get_if<Str>(&arg)) {
        return m_overlay_content.FindAreaIndex(*name);
    }
    return {};
}

bool LuauRuntime::WarpToArea(u32 area_index, Opt<Vec2> explicit_spawn, bool push_return) {
    const FieldMap* loaded = m_ctx.areas.GetOrLoad(m_overlay_content, area_index);
    if (!loaded) return false;
    if (push_return) {
        m_ctx.session.return_point = ReturnPoint{
            m_ctx.session.current_area_index,
            {m_ctx.session.player_position.x, m_ctx.session.player_position.z},
        };
    }
    Vec2 spawn{0.0f, 0.0f};
    if (explicit_spawn) {
        spawn = *explicit_spawn;
    } else if (const auto custom = CustomAreaSpawn(area_index)) {
        spawn = *custom;
    }
    m_ctx.session.current_area_index = area_index;
    m_ctx.session.current_area_id = loaded->area_id;
    m_ctx.session.player_position = Vec3{spawn.x, 0.0f, spawn.y};
    if (m_hooks.on_warp) m_hooks.on_warp(area_index, spawn, push_return);
    m_world.EventsBus().Emit<AreaRequested>(AreaRequested{area_index, spawn, push_return});
    m_world.EventsBus().Emit<AreaLoaded>(AreaLoaded{area_index, loaded->area_id});
    return true;
}

core::StrID LuauRuntime::ResolveItemKey(const sim::LuauScalar& arg) {
    if (const auto* s = std::get_if<Str>(&arg)) {
        if (s->empty()) return {};
        return core::StrID{*s};
    }
    if (const auto* n = std::get_if<f64>(&arg)) {
        if (!std::isfinite(*n) || *n < 0.0) return {};
        const u32 item_num = static_cast<u32>(*n);
        return core::StrID{"item_" + std::to_string(item_num)};
    }
    return {};
}

entt::entity LuauRuntime::ResolveActorEntity(Span<const sim::LuauScalar> args, usize index) const {
    if (index < args.size()) {
        if (const auto* n = std::get_if<f64>(&args[index]); n && std::isfinite(*n) && *n >= 0.0) {
            using Raw = decltype(entt::to_integral(entt::entity{}));
            return static_cast<entt::entity>(static_cast<Raw>(*n));
        }
    }
    if (m_ctx.party.leader != entt::null) return m_ctx.party.leader;
    return m_ctx.leader;
}

bool LuauRuntime::GetFlagBit(u64 flag_id) const noexcept {
    const auto word = static_cast<usize>(flag_id / kBitsPerWord);
    const u64 mask = u64{1} << (flag_id % kBitsPerWord);
    return word < m_ctx.flags.size() && (m_ctx.flags[word] & mask) != 0u;
}

void LuauRuntime::SetFlagBit(u64 flag_id, bool value) {
    const auto word = static_cast<usize>(flag_id / kBitsPerWord);
    const u64 mask = u64{1} << (flag_id % kBitsPerWord);
    if (word >= m_ctx.flags.size()) m_ctx.flags.resize(word + 1u, 0u);
    if (value) {
        m_ctx.flags[word] |= mask;
    } else {
        m_ctx.flags[word] &= ~mask;
    }
}

namespace {

using ApiResult = Expected<std::vector<sim::LuauScalar>, Str>;

[[nodiscard]] Opt<u64> ParseNonNegU64Arg(Span<const sim::LuauScalar> args) noexcept {
    if (args.empty() || !std::holds_alternative<f64>(args[0])) return std::nullopt;
    const f64 v = ScalarNum(args[0], -1.0);
    if (v < 0.0) return std::nullopt;
    return static_cast<u64>(v);
}

[[nodiscard]] entt::entity SpawnScriptCharacter(entt::registry& registry, const Vec3& pos, StrView slug,
                                                const StringMap<CustomCharacterProto>& protos, u32& next_char_id) {
    const entt::entity member = registry.create();
    CharacterIdentity ident{};
    ident.slug = core::StrID{slug};
    ident.joined = true;
    systems::BaseAttributes base{};
    if (const auto it = protos.find(Str{slug}); it != protos.end()) {
        ident.character_id = it->second.character_id;
        ident.age_stage = it->second.age_stage;
        CopyIdentityName(ident, it->second.name);
        base.level = it->second.level;
        base.max_hp = it->second.max_hp;
        base.max_ap = it->second.max_ap;
        base.power = it->second.power;
        base.defense = it->second.defense;
        base.agility = it->second.agility;
        base.intelligence = it->second.intelligence;
        base.luck = it->second.luck;
    } else {
        ident.character_id = next_char_id++;
        CopyIdentityName(ident, slug);
    }
    registry.emplace<CharacterIdentity>(member, ident);
    registry.emplace<Transform3D>(member, Transform3D{pos});
    registry.emplace<systems::BaseAttributes>(member, base);
    registry.emplace<systems::Vitals>(member, systems::Vitals{base.max_hp, base.max_ap});
    systems::MarkStatsDirty(registry, member);
    (void)systems::ResolveDirtyStats(registry);
    return member;
}

[[nodiscard]] u32 RestorePartyMemberVitals(entt::registry& registry, entt::entity member) {
    if (member == entt::null || !registry.valid(member)) return 0u;
    auto* vitals = registry.try_get<systems::Vitals>(member);
    if (vitals == nullptr) return 0u;
    i64 max_hp = vitals->hp;
    i64 max_ap = vitals->ap;
    if (const auto* resolved = registry.try_get<systems::ResolvedAttributes>(member)) {
        max_hp = resolved->max_hp;
        max_ap = resolved->max_ap;
    } else if (const auto* base = registry.try_get<systems::BaseAttributes>(member)) {
        max_hp = base->max_hp;
        max_ap = base->max_ap;
    }
    vitals->hp = max_hp;
    vitals->ap = max_ap;
    return 1u;
}

[[nodiscard]] Opt<Vec2> ParseOptionalWarpSpawn(Span<const sim::LuauScalar> args) noexcept {
    if (args.size() >= kWarpSpawnArgCount && std::holds_alternative<f64>(args[1]) &&
        std::holds_alternative<f64>(args[2])) {
        return Vec2{static_cast<f32>(ScalarNum(args[1])), static_cast<f32>(ScalarNum(args[2]))};
    }
    return std::nullopt;
}

struct ParsedCustomAreaArgs {
    Str id;
    u32 width = kDefaultCustomAreaSize;
    u32 height = kDefaultCustomAreaSize;
    Vec2 spawn{0.0f, 0.0f};
    Str name;
    bool wall_border = true;
};

[[nodiscard]] Opt<ParsedCustomAreaArgs> ParseCustomAreaArgs(Span<const sim::LuauScalar> args) {
    if (args.size() < kMinRegisterAreaArgs) return std::nullopt;
    ParsedCustomAreaArgs out{};
    out.id = ScalarStr(args[0]);
    if (out.id.empty()) return std::nullopt;
    if (args.size() > kAreaWidthArg) {
        out.width = static_cast<u32>(std::clamp(ScalarNum(args[kAreaWidthArg], kDefaultCustomAreaSize), 1.0,
                                                static_cast<f64>(kMaxCustomAreaSize)));
    }
    if (args.size() > kAreaHeightArg) {
        out.height = static_cast<u32>(std::clamp(ScalarNum(args[kAreaHeightArg], kDefaultCustomAreaSize), 1.0,
                                                 static_cast<f64>(kMaxCustomAreaSize)));
    }
    const f64 default_sx = static_cast<f64>(out.width) * 0.5;
    const f64 default_sy = static_cast<f64>(out.height) * 0.5;
    out.spawn.x =
        static_cast<f32>(args.size() > kAreaSpawnXArg ? ScalarNum(args[kAreaSpawnXArg], default_sx) : default_sx);
    out.spawn.y =
        static_cast<f32>(args.size() > kAreaSpawnYArg ? ScalarNum(args[kAreaSpawnYArg], default_sy) : default_sy);
    out.name = args.size() > kAreaNameArg ? ScalarStr(args[kAreaNameArg]) : out.id;
    out.wall_border = args.size() > kAreaWallArg ? ScalarBool(args[kAreaWallArg], true) : true;
    return out;
}

[[nodiscard]] bool ParseWeatherArgs(Span<const sim::LuauScalar> args, Str& out_kind, f32& out_intensity) {
    const auto weather = args.empty() ? std::nullopt : ParseWeatherName(args[0]);
    if (!weather) return false;
    const f64 default_intensity = (*weather == "clear") ? 0.0 : 1.0;
    const f64 raw_intensity =
        args.size() >= kWeatherArgCount ? ScalarNum(args[1], default_intensity) : default_intensity;
    out_kind = Str{*weather};
    out_intensity = static_cast<f32>(std::clamp(raw_intensity, 0.0, 1.0));
    return true;
}

[[nodiscard]] std::vector<sim::LuauScalar> CollectCustomAreaNames(Span<const u32> indices, Span<const FieldMap> areas) {
    std::vector<sim::LuauScalar> out;
    out.reserve(indices.size());
    for (const u32 idx : indices) {
        if (idx < areas.size() && !areas[idx].area_id.empty()) {
            out.emplace_back(areas[idx].area_id);
        } else {
            out.emplace_back("area_" + std::to_string(idx));
        }
    }
    return out;
}

[[nodiscard]] std::pair<u32, usize> ParseDialogueArgs(Span<const sim::LuauScalar> args, u32 default_area) {
    const auto msg_idx = static_cast<usize>(std::max(0.0, ScalarNum(args[0])));
    const u32 area = args.size() >= 2 ? static_cast<u32>(std::max(0.0, ScalarNum(args[1]))) : default_area;
    return {area, msg_idx};
}

[[nodiscard]] std::pair<u32, u32> ParseBattleSlotArea(Span<const sim::LuauScalar> args, u32 default_area) {
    const u32 slot =
        args.size() > kBattleSlotArg ? static_cast<u32>(std::max(0.0, ScalarNum(args[kBattleSlotArg]))) : 0u;
    const u32 area =
        args.size() > kBattleAreaArg ? static_cast<u32>(std::max(0.0, ScalarNum(args[kBattleAreaArg]))) : default_area;
    return {slot, area};
}

[[nodiscard]] entt::entity ResolvePartyAddTarget(entt::registry& registry, const Vec3& pos,
                                                 const StringMap<CustomCharacterProto>& protos, u32& next_char_id,
                                                 Span<const sim::LuauScalar> args) {
    if (args.empty()) return entt::null;
    if (const auto* slug = std::get_if<Str>(args.data())) {
        return SpawnScriptCharacter(registry, pos, *slug, protos, next_char_id);
    }
    if (const auto* raw = std::get_if<f64>(args.data()); raw && std::isfinite(*raw) && *raw >= 0.0) {
        using Raw = decltype(entt::to_integral(entt::entity{}));
        const auto candidate = static_cast<entt::entity>(static_cast<Raw>(*raw));
        if (registry.valid(candidate)) return candidate;
    }
    return entt::null;
}

} // namespace

void LuauRuntime::RegisterSessionGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("mode", [this](StrView, Span<const sim::LuauScalar>) -> ApiResult {
        return std::vector<sim::LuauScalar>{Str{ModeName(m_ctx.session.mode)}};
    });
    reg("set_mode", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto next = args.empty() ? std::nullopt : ParseModeName(ScalarStr(args[0]));
        if (!next) return std::vector<sim::LuauScalar>{false};
        const GameMode prev = m_ctx.session.mode;
        m_ctx.session.mode = *next;
        if (m_hooks.on_set_mode) m_hooks.on_set_mode(*next);
        m_world.EventsBus().Emit<ModeChanged>(ModeChanged{prev, *next});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("area", [this](StrView, Span<const sim::LuauScalar>) -> ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.session.current_area_index),
                                            m_ctx.session.current_area_id};
    });
    reg("warp", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto area_index = args.empty() ? std::nullopt : ResolveAreaIndex(args[0]);
        if (!area_index) return std::vector<sim::LuauScalar>{false};
        const bool push_return = args.size() >= kWarpReturnArgCount && ScalarBool(args[3]);
        return std::vector<sim::LuauScalar>{WarpToArea(*area_index, ParseOptionalWarpSpawn(args), push_return)};
    });
    reg("chapter", [this](StrView, Span<const sim::LuauScalar>) -> ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.session.chapter)};
    });
    reg("set_chapter", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto v = ParseNonNegU64Arg(args);
        if (!v) return std::vector<sim::LuauScalar>{false};
        m_ctx.session.chapter = static_cast<u32>(*v);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("get_flag", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto id = ParseNonNegU64Arg(args);
        return std::vector<sim::LuauScalar>{id ? GetFlagBit(*id) : false};
    });
    reg("set_flag", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto id = args.size() >= 2 ? ParseNonNegU64Arg(args) : std::nullopt;
        if (!id) return std::vector<sim::LuauScalar>{false};
        SetFlagBit(*id, ScalarBool(args[1]));
        return std::vector<sim::LuauScalar>{true};
    });
}

void LuauRuntime::RegisterPartyGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("party_add", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const entt::entity member = ResolvePartyAddTarget(m_world.Registry(), m_ctx.session.player_position,
                                                          m_characters, m_next_character_id, args);
        const bool active = args.size() >= 2 ? ScalarBool(args[1], true) : true;
        if (member == entt::null || !systems::AddPartyMember(m_ctx.party, member, active)) {
            return std::vector<sim::LuauScalar>{std::monostate{}};
        }
        m_ctx.leader = m_ctx.party.leader;
        return std::vector<sim::LuauScalar>{EntityScalar(member)};
    });
    reg("party_remove", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const bool ok =
            ParseNonNegU64Arg(args).has_value() && systems::RemovePartyMember(m_ctx.party, ResolveActorEntity(args, 0));
        if (ok) m_ctx.leader = m_ctx.party.leader;
        return std::vector<sim::LuauScalar>{ok};
    });
    reg("party_swap", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const bool ok = args.size() >= 2 && systems::SwapActiveReserve(m_ctx.party, ResolveActorEntity(args, 0),
                                                                       ResolveActorEntity(args, 1));
        if (ok) m_ctx.leader = m_ctx.party.leader;
        return std::vector<sim::LuauScalar>{ok};
    });
    reg("party_leader", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const bool ok = !args.empty() && systems::SetPartyLeader(m_ctx.party, ResolveActorEntity(args, 0));
        if (ok) m_ctx.leader = m_ctx.party.leader;
        return std::vector<sim::LuauScalar>{ok};
    });
    reg("heal_party", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const bool include_reserve = args.size() < kDefaultHealPartyArgCount || ScalarBool(args[0], true);
        u32 healed = 0u;
        for (const entt::entity member : m_ctx.party.active_members) {
            healed += RestorePartyMemberVitals(m_world.Registry(), member);
        }
        if (include_reserve) {
            for (const entt::entity member : m_ctx.party.reserve_members) {
                healed += RestorePartyMemberVitals(m_world.Registry(), member);
            }
        }
        return std::vector<sim::LuauScalar>{static_cast<f64>(healed)};
    });
}

void LuauRuntime::RegisterEconomyGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("give_item", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{0.0};
        const i64 qty = args.size() >= 2 ? static_cast<i64>(std::llround(ScalarNum(args[1], 1.0))) : 1;
        return std::vector<sim::LuauScalar>{
            static_cast<f64>(systems::AddStack(m_ctx.inventory, ResolveItemKey(args[0]), qty))};
    });
    reg("take_item", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const i64 qty = args.size() >= 2 ? static_cast<i64>(std::llround(ScalarNum(args[1], 1.0))) : 1;
        return std::vector<sim::LuauScalar>{systems::RemoveStack(m_ctx.inventory, ResolveItemKey(args[0]), qty)};
    });
    reg("item_count", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{0.0};
        return std::vector<sim::LuauScalar>{
            static_cast<f64>(systems::StackCount(m_ctx.inventory, ResolveItemKey(args[0])))};
    });
    reg("zenny", [this](StrView, Span<const sim::LuauScalar>) -> ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.inventory.currency)};
    });
    reg("add_zenny", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const i64 delta = args.empty() ? 0 : static_cast<i64>(std::llround(ScalarNum(args[0], 0.0)));
        m_ctx.inventory.currency = std::max<i64>(0, m_ctx.inventory.currency + delta);
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.inventory.currency)};
    });
    reg("unlock_gene", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const Str gene = args.empty() ? Str{} : ScalarStr(args[0]);
        if (gene.empty()) return std::vector<sim::LuauScalar>{false};
        return std::vector<sim::LuauScalar>{
            systems::UnlockGene(m_world.Registry(), ResolveActorEntity(args, 1), core::StrID{gene})};
    });
    reg("enroll_master", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const Str master = args.empty() ? Str{} : ScalarStr(args[0]);
        const entt::entity actor = ResolveActorEntity(args, 1);
        if (master.empty() || actor == entt::null || !m_world.Registry().valid(actor)) {
            return std::vector<sim::LuauScalar>{false};
        }
        systems::EnrollMaster(m_world.Registry(), actor, core::StrID{master});
        return std::vector<sim::LuauScalar>{true};
    });
}

namespace {

struct MediaApiState {
    sim::LuauHost* host = nullptr;
    sim::EventBus* bus = nullptr;
    const RuntimeHooks* hooks = nullptr;
    AudioCueRing* audio_cues = nullptr;
    const u32* current_area_index = nullptr;
    Str* last_music_area = nullptr;
    i32* last_music_track = nullptr;
    Str* status_banner = nullptr;
};

void RegisterWorldMediaApi(MediaApiState s) {
    auto reg = [s](StrView name, sim::LuauHostFn fn) { s.host->RegisterHostFunction("game", name, std::move(fn)); };
    reg("start_dialogue", [s](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto [area, msg_idx] = ParseDialogueArgs(args, *s.current_area_index);
        if (s.hooks->on_start_dialogue) s.hooks->on_start_dialogue(area, msg_idx);
        s.bus->Emit<DialogueStarted>(DialogueStarted{area, msg_idx});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("open_shop", [s](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto store_idx = static_cast<u32>(std::max(0.0, ScalarNum(args[0])));
        if (s.hooks->on_open_shop) s.hooks->on_open_shop(store_idx);
        s.bus->Emit<ShopOpened>(ShopOpened{store_idx});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("play_music", [s](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const Str area_id = args.empty() ? Str{} : ScalarStr(args[0]);
        if (area_id.empty()) return std::vector<sim::LuauScalar>{false};
        *s.last_music_area = area_id;
        *s.last_music_track = args.size() >= 2 ? static_cast<i32>(ScalarNum(args[1])) : 0;
        if (s.hooks->on_play_music) s.hooks->on_play_music(area_id, *s.last_music_track);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("play_sound", [s](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const Str cue = args.empty() ? Str{} : ScalarStr(args[0]);
        if (cue.empty()) return std::vector<sim::LuauScalar>{false};
        if (const auto kind = ParseAudioCue(cue)) EmitAudioCue(s.bus, s.audio_cues, *kind);
        if (s.hooks->on_play_sound) s.hooks->on_play_sound(cue);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("notify", [s](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        *s.status_banner = ScalarStr(args[0]);
        if (s.hooks->on_notify) s.hooks->on_notify(*s.status_banner);
        return std::vector<sim::LuauScalar>{true};
    });
}

} // namespace

void LuauRuntime::RegisterWorldGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };
    auto battle_fn = [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto [slot, area] = ParseBattleSlotArea(args, m_ctx.session.current_area_index);
        TriggerBattle(slot, area, args.size() > kBattleScriptedArg && ScalarBool(args[kBattleScriptedArg]));
        return std::vector<sim::LuauScalar>{true};
    };

    reg("start_battle", battle_fn);
    reg("trigger_battle", std::move(battle_fn));
    reg("set_weather", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        if (!ParseWeatherArgs(args, m_weather_kind, m_weather_intensity)) return std::vector<sim::LuauScalar>{false};
        if (m_hooks.on_set_weather) m_hooks.on_set_weather(m_weather_kind, m_weather_intensity);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("register_custom_area", [this](StrView, Span<const sim::LuauScalar> args) -> ApiResult {
        const auto parsed = ParseCustomAreaArgs(args);
        if (!parsed) return std::vector<sim::LuauScalar>{std::monostate{}};
        return std::vector<sim::LuauScalar>{static_cast<f64>(RegisterCustomArea(
            parsed->id, parsed->width, parsed->height, parsed->spawn, parsed->name, parsed->wall_border))};
    });
    reg("custom_areas", [this](StrView, Span<const sim::LuauScalar>) -> ApiResult {
        return CollectCustomAreaNames(CustomAreaIndices(), m_overlay_content.areas);
    });
    RegisterWorldMediaApi({&m_host, &m_world.EventsBus(), &m_hooks, &m_audio_cues, &m_ctx.session.current_area_index,
                           &m_last_music_area, &m_last_music_track, &m_ctx.session.status_banner});
}

void LuauRuntime::RegisterGameApi() {
    RegisterSessionGameApi();
    RegisterPartyGameApi();
    RegisterEconomyGameApi();
    RegisterWorldGameApi();
}

} // namespace bof3::scripting
