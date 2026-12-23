#include "luau_runtime.hpp"

#include <bof3/systems/stats.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bof3::scripting {

namespace {

constexpr usize kVfsScriptCount = 4u;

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

void LuauRuntime::PersistModSaves() {
    m_host.PersistModSaves();
}

void LuauRuntime::RestoreModSaves() {
    m_host.RestoreModSaves();
}

void LuauRuntime::TriggerBattle(u32 slot, u32 area, bool scripted) {
    if (m_hooks.on_start_battle) m_hooks.on_start_battle(area, slot, scripted);
    m_world.EventsBus().Emit<BattleStarted>(BattleStarted{area, slot, scripted, false, false});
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
        const auto item_num = static_cast<u32>(*n);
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
    const auto word = static_cast<usize>(flag_id / detail::kBitsPerWord);
    const u64 mask = u64{1} << (flag_id % detail::kBitsPerWord);
    return word < m_ctx.flags.size() && (m_ctx.flags[word] & mask) != 0u;
}

void LuauRuntime::SetFlagBit(u64 flag_id, bool value) {
    const auto word = static_cast<usize>(flag_id / detail::kBitsPerWord);
    const u64 mask = u64{1} << (flag_id % detail::kBitsPerWord);
    if (word >= m_ctx.flags.size()) m_ctx.flags.resize(word + 1u, 0u);
    if (value) {
        m_ctx.flags[word] |= mask;
    } else {
        m_ctx.flags[word] &= ~mask;
    }
}

} // namespace bof3::scripting
