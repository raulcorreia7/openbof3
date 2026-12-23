#include <bof3/components.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/stats.hpp>

#include "luau_internal.hpp"
#include "luau_runtime.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bof3::scripting {

namespace {

constexpr usize kWarpSpawnArgCount = 3u;
constexpr usize kWarpReturnArgCount = 4u;
constexpr usize kWarpReturnArg = 3u;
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

[[nodiscard]] Opt<u64> ParseNonNegU64Arg(Span<const sim::LuauScalar> args) noexcept {
    if (args.empty() || !std::holds_alternative<f64>(args[0])) return std::nullopt;
    const f64 v = detail::ScalarNum(args[0], -1.0);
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
        detail::CopyIdentityName(ident, it->second.name);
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
        detail::CopyIdentityName(ident, slug);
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

[[nodiscard]] u32 HealPartyMembers(entt::registry& registry, const systems::PartyRoster& party, bool include_reserve) {
    u32 healed = 0u;
    for (const entt::entity member : party.active_members) {
        healed += RestorePartyMemberVitals(registry, member);
    }
    if (include_reserve) {
        for (const entt::entity member : party.reserve_members) {
            healed += RestorePartyMemberVitals(registry, member);
        }
    }
    return healed;
}

[[nodiscard]] detail::ApiResult SyncPartyLeader(GameContext& ctx, bool ok) {
    if (ok) ctx.leader = ctx.party.leader;
    return std::vector<sim::LuauScalar>{ok};
}

[[nodiscard]] Opt<Vec2> ParseOptionalWarpSpawn(Span<const sim::LuauScalar> args) noexcept {
    if (args.size() >= kWarpSpawnArgCount && std::holds_alternative<f64>(args[1]) &&
        std::holds_alternative<f64>(args[2])) {
        return Vec2{static_cast<f32>(detail::ScalarNum(args[1])), static_cast<f32>(detail::ScalarNum(args[2]))};
    }
    return std::nullopt;
}

struct ParsedCustomAreaArgs {
    Str id;
    u32 width = detail::kDefaultCustomAreaSize;
    u32 height = detail::kDefaultCustomAreaSize;
    Vec2 spawn{0.0f, 0.0f};
    Str name;
    bool wall_border = true;
};

[[nodiscard]] Opt<ParsedCustomAreaArgs> ParseCustomAreaArgs(Span<const sim::LuauScalar> args) {
    if (args.size() < kMinRegisterAreaArgs) return std::nullopt;
    ParsedCustomAreaArgs out{};
    out.id = detail::ScalarStr(args[0]);
    if (out.id.empty()) return std::nullopt;
    if (args.size() > kAreaWidthArg) {
        out.width = static_cast<u32>(std::clamp(detail::ScalarNum(args[kAreaWidthArg], detail::kDefaultCustomAreaSize),
                                                1.0, static_cast<f64>(detail::kMaxCustomAreaSize)));
    }
    if (args.size() > kAreaHeightArg) {
        out.height =
            static_cast<u32>(std::clamp(detail::ScalarNum(args[kAreaHeightArg], detail::kDefaultCustomAreaSize), 1.0,
                                        static_cast<f64>(detail::kMaxCustomAreaSize)));
    }
    const f64 default_sx = static_cast<f64>(out.width) * 0.5;
    const f64 default_sy = static_cast<f64>(out.height) * 0.5;
    out.spawn.x = static_cast<f32>(args.size() > kAreaSpawnXArg ? detail::ScalarNum(args[kAreaSpawnXArg], default_sx)
                                                                : default_sx);
    out.spawn.y = static_cast<f32>(args.size() > kAreaSpawnYArg ? detail::ScalarNum(args[kAreaSpawnYArg], default_sy)
                                                                : default_sy);
    out.name = args.size() > kAreaNameArg ? detail::ScalarStr(args[kAreaNameArg]) : out.id;
    out.wall_border = args.size() > kAreaWallArg ? detail::ScalarBool(args[kAreaWallArg], true) : true;
    return out;
}

[[nodiscard]] bool ParseWeatherArgs(Span<const sim::LuauScalar> args, Str& out_kind, f32& out_intensity) {
    const auto weather = args.empty() ? std::nullopt : detail::ParseWeatherName(args[0]);
    if (!weather) return false;
    const f64 default_intensity = (*weather == "clear") ? 0.0 : 1.0;
    const f64 raw_intensity =
        args.size() >= kWeatherArgCount ? detail::ScalarNum(args[1], default_intensity) : default_intensity;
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
    const auto msg_idx = static_cast<usize>(std::max(0.0, detail::ScalarNum(args[0])));
    const u32 area = args.size() >= 2 ? static_cast<u32>(std::max(0.0, detail::ScalarNum(args[1]))) : default_area;
    return {area, msg_idx};
}

[[nodiscard]] std::pair<u32, u32> ParseBattleSlotArea(Span<const sim::LuauScalar> args, u32 default_area) {
    const u32 slot =
        args.size() > kBattleSlotArg ? static_cast<u32>(std::max(0.0, detail::ScalarNum(args[kBattleSlotArg]))) : 0u;
    const u32 area = args.size() > kBattleAreaArg
                         ? static_cast<u32>(std::max(0.0, detail::ScalarNum(args[kBattleAreaArg])))
                         : default_area;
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

void RegisterWorldInteractionApi(MediaApiState s) {
    auto reg = [s](StrView name, sim::LuauHostFn fn) { s.host->RegisterHostFunction("game", name, std::move(fn)); };
    reg("start_dialogue", [s](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto [area, msg_idx] = ParseDialogueArgs(args, *s.current_area_index);
        if (s.hooks->on_start_dialogue) s.hooks->on_start_dialogue(area, msg_idx);
        s.bus->Emit<DialogueStarted>(DialogueStarted{area, msg_idx});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("open_shop", [s](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const auto store_idx = static_cast<u32>(std::max(0.0, detail::ScalarNum(args[0])));
        if (s.hooks->on_open_shop) s.hooks->on_open_shop(store_idx);
        s.bus->Emit<ShopOpened>(ShopOpened{store_idx});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("notify", [s](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        *s.status_banner = detail::ScalarStr(args[0]);
        if (s.hooks->on_notify) s.hooks->on_notify(*s.status_banner);
        return std::vector<sim::LuauScalar>{true};
    });
}

void RegisterWorldAudioApi(MediaApiState s) {
    auto reg = [s](StrView name, sim::LuauHostFn fn) { s.host->RegisterHostFunction("game", name, std::move(fn)); };
    reg("play_music", [s](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const Str area_id = args.empty() ? Str{} : detail::ScalarStr(args[0]);
        if (area_id.empty()) return std::vector<sim::LuauScalar>{false};
        *s.last_music_area = area_id;
        *s.last_music_track = args.size() >= 2 ? static_cast<i32>(detail::ScalarNum(args[1])) : 0;
        if (s.hooks->on_play_music) s.hooks->on_play_music(area_id, *s.last_music_track);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("play_sound", [s](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const Str cue = args.empty() ? Str{} : detail::ScalarStr(args[0]);
        if (cue.empty()) return std::vector<sim::LuauScalar>{false};
        if (const auto kind = detail::ParseAudioCue(cue)) EmitAudioCue(s.bus, s.audio_cues, *kind);
        if (s.hooks->on_play_sound) s.hooks->on_play_sound(cue);
        return std::vector<sim::LuauScalar>{true};
    });
}

} // namespace

void LuauRuntime::RegisterSessionGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("mode", [this](StrView, Span<const sim::LuauScalar>) -> detail::ApiResult {
        return std::vector<sim::LuauScalar>{Str{ModeName(m_ctx.session.mode)}};
    });
    reg("set_mode", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto next = args.empty() ? std::nullopt : detail::ParseModeName(detail::ScalarStr(args[0]));
        if (!next) return std::vector<sim::LuauScalar>{false};
        const GameMode prev = m_ctx.session.mode;
        m_ctx.session.mode = *next;
        if (m_hooks.on_set_mode) m_hooks.on_set_mode(*next);
        m_world.EventsBus().Emit<ModeChanged>(ModeChanged{prev, *next});
        return std::vector<sim::LuauScalar>{true};
    });
    reg("area", [this](StrView, Span<const sim::LuauScalar>) -> detail::ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.session.current_area_index),
                                            m_ctx.session.current_area_id};
    });
    reg("warp", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto area_index = args.empty() ? std::nullopt : ResolveAreaIndex(args[0]);
        if (!area_index) return std::vector<sim::LuauScalar>{false};
        const bool push_return = args.size() >= kWarpReturnArgCount && detail::ScalarBool(args[kWarpReturnArg]);
        return std::vector<sim::LuauScalar>{WarpToArea(*area_index, ParseOptionalWarpSpawn(args), push_return)};
    });
    reg("chapter", [this](StrView, Span<const sim::LuauScalar>) -> detail::ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.session.chapter)};
    });
    reg("set_chapter", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto v = ParseNonNegU64Arg(args);
        if (!v) return std::vector<sim::LuauScalar>{false};
        m_ctx.session.chapter = static_cast<u32>(*v);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("get_flag", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto id = ParseNonNegU64Arg(args);
        return std::vector<sim::LuauScalar>{id ? GetFlagBit(*id) : false};
    });
    reg("set_flag", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto id = args.size() >= 2 ? ParseNonNegU64Arg(args) : std::nullopt;
        if (!id) return std::vector<sim::LuauScalar>{false};
        SetFlagBit(*id, detail::ScalarBool(args[1]));
        return std::vector<sim::LuauScalar>{true};
    });
}

void LuauRuntime::RegisterPartyGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("party_add", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const entt::entity member = ResolvePartyAddTarget(m_world.Registry(), m_ctx.session.player_position,
                                                          m_characters, m_next_character_id, args);
        const bool active = args.size() >= 2 ? detail::ScalarBool(args[1], true) : true;
        if (member == entt::null || !systems::AddPartyMember(m_ctx.party, member, active)) {
            return std::vector<sim::LuauScalar>{std::monostate{}};
        }
        m_ctx.leader = m_ctx.party.leader;
        return std::vector<sim::LuauScalar>{detail::EntityScalar(member)};
    });
    reg("party_remove", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const bool ok =
            ParseNonNegU64Arg(args).has_value() && systems::RemovePartyMember(m_ctx.party, ResolveActorEntity(args, 0));
        return SyncPartyLeader(m_ctx, ok);
    });
    reg("party_swap", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const bool ok = args.size() >= 2 && systems::SwapActiveReserve(m_ctx.party, ResolveActorEntity(args, 0),
                                                                       ResolveActorEntity(args, 1));
        return SyncPartyLeader(m_ctx, ok);
    });
    reg("party_leader", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const bool ok = !args.empty() && systems::SetPartyLeader(m_ctx.party, ResolveActorEntity(args, 0));
        return SyncPartyLeader(m_ctx, ok);
    });
    reg("heal_party", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const bool include_reserve = args.size() < kDefaultHealPartyArgCount || detail::ScalarBool(args[0], true);
        return std::vector<sim::LuauScalar>{
            static_cast<f64>(HealPartyMembers(m_world.Registry(), m_ctx.party, include_reserve))};
    });
}

void LuauRuntime::RegisterEconomyGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };

    reg("give_item", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{0.0};
        const i64 qty = args.size() >= 2 ? static_cast<i64>(std::llround(detail::ScalarNum(args[1], 1.0))) : 1;
        return std::vector<sim::LuauScalar>{
            static_cast<f64>(systems::AddStack(m_ctx.inventory, ResolveItemKey(args[0]), qty))};
    });
    reg("take_item", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{false};
        const i64 qty = args.size() >= 2 ? static_cast<i64>(std::llround(detail::ScalarNum(args[1], 1.0))) : 1;
        return std::vector<sim::LuauScalar>{systems::RemoveStack(m_ctx.inventory, ResolveItemKey(args[0]), qty)};
    });
    reg("item_count", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (args.empty()) return std::vector<sim::LuauScalar>{0.0};
        return std::vector<sim::LuauScalar>{
            static_cast<f64>(systems::StackCount(m_ctx.inventory, ResolveItemKey(args[0])))};
    });
    reg("zenny", [this](StrView, Span<const sim::LuauScalar>) -> detail::ApiResult {
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.inventory.currency)};
    });
    reg("add_zenny", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const i64 delta = args.empty() ? 0 : static_cast<i64>(std::llround(detail::ScalarNum(args[0], 0.0)));
        m_ctx.inventory.currency = std::max<i64>(0, m_ctx.inventory.currency + delta);
        return std::vector<sim::LuauScalar>{static_cast<f64>(m_ctx.inventory.currency)};
    });
    reg("unlock_gene", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const Str gene = args.empty() ? Str{} : detail::ScalarStr(args[0]);
        if (gene.empty()) return std::vector<sim::LuauScalar>{false};
        return std::vector<sim::LuauScalar>{
            systems::UnlockGene(m_world.Registry(), ResolveActorEntity(args, 1), core::StrID{gene})};
    });
    reg("enroll_master", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const Str master = args.empty() ? Str{} : detail::ScalarStr(args[0]);
        const entt::entity actor = ResolveActorEntity(args, 1);
        if (master.empty() || actor == entt::null || !m_world.Registry().valid(actor)) {
            return std::vector<sim::LuauScalar>{false};
        }
        systems::EnrollMaster(m_world.Registry(), actor, core::StrID{master});
        return std::vector<sim::LuauScalar>{true};
    });
}

void LuauRuntime::RegisterWorldGameApi() {
    auto reg = [this](StrView name, sim::LuauHostFn fn) { m_host.RegisterHostFunction("game", name, std::move(fn)); };
    auto battle_fn = [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto [slot, area] = ParseBattleSlotArea(args, m_ctx.session.current_area_index);
        TriggerBattle(slot, area, args.size() > kBattleScriptedArg && detail::ScalarBool(args[kBattleScriptedArg]));
        return std::vector<sim::LuauScalar>{true};
    };

    reg("start_battle", battle_fn);
    reg("trigger_battle", std::move(battle_fn));
    reg("set_weather", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        if (!ParseWeatherArgs(args, m_weather_kind, m_weather_intensity)) return std::vector<sim::LuauScalar>{false};
        if (m_hooks.on_set_weather) m_hooks.on_set_weather(m_weather_kind, m_weather_intensity);
        return std::vector<sim::LuauScalar>{true};
    });
    reg("register_custom_area", [this](StrView, Span<const sim::LuauScalar> args) -> detail::ApiResult {
        const auto parsed = ParseCustomAreaArgs(args);
        if (!parsed) return std::vector<sim::LuauScalar>{std::monostate{}};
        return std::vector<sim::LuauScalar>{static_cast<f64>(RegisterCustomArea(
            parsed->id, parsed->width, parsed->height, parsed->spawn, parsed->name, parsed->wall_border))};
    });
    reg("custom_areas", [this](StrView, Span<const sim::LuauScalar>) -> detail::ApiResult {
        return CollectCustomAreaNames(CustomAreaIndices(), m_overlay_content.areas);
    });
    const MediaApiState media{&m_host,
                              &m_world.EventsBus(),
                              &m_hooks,
                              &m_audio_cues,
                              &m_ctx.session.current_area_index,
                              &m_last_music_area,
                              &m_last_music_track,
                              &m_ctx.session.status_banner};
    RegisterWorldInteractionApi(media);
    RegisterWorldAudioApi(media);
}

void LuauRuntime::RegisterGameApi() {
    RegisterSessionGameApi();
    RegisterPartyGameApi();
    RegisterEconomyGameApi();
    RegisterWorldGameApi();
}

} // namespace bof3::scripting
