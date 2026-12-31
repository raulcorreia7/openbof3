#include <engine/core/log/log.hpp>

#include "luau_values.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace sim {

RuleTag::RuleTag(const char* text) noexcept {
    assign(text ? StrView{text} : StrView{});
}

RuleTag::RuleTag(StrView text) noexcept {
    assign(text);
}

RuleTag::RuleTag(const Str& text) noexcept {
    assign(StrView{text});
}

void RuleTag::assign(StrView text) noexcept {
    m_ext = nullptr;
    m_len = 0;
    if (text.empty()) return;
    if (text.size() <= kInlineCapacity) {
        std::memcpy(m_inline.data(), text.data(), text.size());
        m_len = text.size();
        return;
    }
    if (m_arena != nullptr) {
        if (auto* dst = m_arena->AllocNoZero<char>(text.size())) {
            std::memcpy(dst, text.data(), text.size());
            m_ext = dst;
            m_len = text.size();
            return;
        }
    }
    std::memcpy(m_inline.data(), text.data(), kInlineCapacity);
    m_len = kInlineCapacity;
}

RuleParamList::RuleParamList(std::initializer_list<std::pair<StrView, f64>> init) noexcept {
    for (const auto& [k, v] : init) {
        insert_or_assign(k, v);
    }
}

void RuleParamList::insert_or_assign(StrView key, f64 value) noexcept {
    for (usize i = 0; i < m_count; ++i) {
        if (Data()[i].first == key) {
            Data()[i].second = value;
            return;
        }
    }
    const StrView stored_key = StoreKey(key);
    if (m_count < m_capacity) {
        Data()[m_count++] = Entry{stored_key, value};
        return;
    }
    if (m_arena == nullptr) return;
    const usize next_cap = m_capacity * 2u;
    auto* next = m_arena->AllocNoZero<Entry>(next_cap);
    if (next == nullptr) return;
    std::memcpy(next, Data(), m_count * sizeof(Entry));
    m_spill = next;
    m_capacity = next_cap;
    m_spill[m_count++] = Entry{stored_key, value};
}

const RuleParamList::Entry* RuleParamList::Find(StrView key) const noexcept {
    for (usize i = 0; i < m_count; ++i) {
        if (Data()[i].first == key) return &Data()[i];
    }
    return nullptr;
}

StrView RuleParamList::StoreKey(StrView key) noexcept {
    if (key.empty()) return {};
    if (m_key_used + key.size() <= kInlineKeyBytes) {
        char* dst = m_key_buf.data() + m_key_used;
        std::memcpy(dst, key.data(), key.size());
        m_key_used += key.size();
        return StrView{dst, key.size()};
    }
    if (m_arena != nullptr) {
        if (auto* dst = m_arena->AllocNoZero<char>(key.size())) {
            std::memcpy(dst, key.data(), key.size());
            return StrView{dst, key.size()};
        }
    }
    return key;
}

namespace {

using Host = LuauHost::Impl;

RuleStage CheckedStage(lua_State* state) {
    const auto name = CheckedName(state, 3);
    if (name == "before") return RuleStage::Before;
    if (name == "resolve") return RuleStage::Resolve;
    if (name == "after") return RuleStage::After;
    luaL_error(state, "rules.add stage must be 'before', 'resolve', or 'after'");
}

int RulesParam(lua_State* state) {
    const auto name = CheckedName(state, 1);
    if (const auto* ctx = GetHost(state)->active_rule) {
        for (const auto& [key, value] : ctx->params) {
            if (key != name) continue;
            lua_pushnumber(state, value);
            return 1;
        }
    }
    lua_pushnil(state);
    return 1;
}

int RulesTag(lua_State* state) {
    if (const auto* ctx = GetHost(state)->active_rule)
        lua_pushlstring(state, ctx->tag.data(), ctx->tag.size());
    else
        lua_pushnil(state);
    return 1;
}

void Quarantine(Host& host, Host::RuleState& rule, StrView reason) noexcept {
    rule.quarantined = true;
    try {
        Str message = "Luau rule failure in mod '" + rule.mod_id + "' rule '" + rule.rule_name + "' (pipeline '" +
                      rule.pipeline_name + "'): ";
        message += reason;
        ENGINE_LOG_CH_WARN(core::LogChannel::Mods, message);
        host.rule_errors.push_back(LuauError{std::move(message)});
    } catch (...) {
        // Leave the rule quarantined even if the diagnostic could not be allocated.
        return;
    }
}

Str RuleError(lua_State* state) {
    if (lua_type(state, -1) != LUA_TSTRING) return "runtime error: non-string value";
    usize length{};
    const auto* text = lua_tolstring(state, -1, &length);
    return Str("runtime error: ").append(text, length);
}

Opt<Str> ApplyRuleResult(lua_State* state, LuauRuleContext& ctx, bool& cancelled) {
    const int value_type = lua_type(state, -2);
    const int cancel_type = lua_type(state, -1);
    if (value_type != LUA_TNUMBER && value_type != LUA_TNIL) {
        return Str("Luau rule value must be a finite number or nil, got ") + lua_typename(state, value_type);
    }
    if (cancel_type != LUA_TBOOLEAN && cancel_type != LUA_TNIL) {
        return Str("Luau rule cancelled result must be boolean or nil, got ") + lua_typename(state, cancel_type);
    }
    if (value_type == LUA_TNUMBER) {
        const f64 value = lua_tonumber(state, -2);
        if (!std::isfinite(value)) return "Luau rule returned a non-finite value";
        ctx.value = value;
    }
    if (cancel_type == LUA_TBOOLEAN) cancelled = lua_toboolean(state, -1) != 0;
    return {};
}

void RunRule(Host& host, Host::RuleState& rule, int ref, LuauRuleContext& ctx, bool& cancelled) {
    lua_State* state = host.FindModState(rule.mod_id);
    if (state == nullptr) return;
    const int base = lua_gettop(state);
    try {
        lua_getref(state, ref);
        lua_pushnumber(state, ctx.value);
        lua_pushboolean(state, cancelled);
        if (host.CallLuaRef(rule.mod_id, ref, 2, 2, &ctx) != 0) {
            Quarantine(host, rule, RuleError(state));
        } else if (auto error = ApplyRuleResult(state, ctx, cancelled)) {
            Quarantine(host, rule, *error);
        }
    } catch (...) {
        Quarantine(host, rule, "Luau rule callback raised a C++ exception");
    }
    lua_settop(state, base);
}

int RulesAdd(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "rules.add");
    const auto pipeline = CheckedName(state, 1);
    const auto name = CheckedName(state, 2);
    const auto stage = CheckedStage(state);
    const auto priority = internal::CheckedPriority(state, 4);
    constexpr int kRuleCallbackArgIndex = 5;
    luaL_checktype(state, kRuleCallbackArgIndex, LUA_TFUNCTION);
    const StrID pipe_id{pipeline};
    const StrID id{name};
    const StrID owner{host.current_mod_id};
    auto& registry = host.world.Rules();
    if (!registry.Accepts<LuauRuleContext>(pipe_id)) luaL_error(state, "rules.add pipeline context type mismatch");
    const int ref = lua_ref(state, 5);
    auto rule = std::make_shared<Host::RuleState>(Str(host.current_mod_id), Str(pipeline), Str(name));
    auto callback = [&host, alive = host.alive_token, rule = std::move(rule), ref](LuauRuleContext& ctx,
                                                                                   bool& cancelled) {
        if (rule->quarantined || !alive->load(std::memory_order_acquire)) return;
        RunRule(host, *rule, ref, ctx, cancelled);
    };
    if (!host.pending) registry.GetOrCreate<LuauRuleContext>(pipe_id).AddRule(owner, id, stage, priority, callback);
    auto& list = host.EnsureModRuntime(host.current_mod_id).registered_rules;
    const auto it =
        std::ranges::find_if(list, [&](const Host::SavedRule& r) { return r.pipe_id == pipe_id && r.rule_id == id; });
    Host::SavedRule entry{owner, pipe_id, id, stage, priority, std::move(callback), ref};
    if (it == list.end())
        list.push_back(std::move(entry));
    else {
        lua_unref(state, it->fn_ref);
        *it = std::move(entry);
    }
    return 0;
}

int RulesRemove(lua_State* state) {
    auto& host = internal::RegistrationHost(state, "rules.remove");
    const auto pipeline = CheckedName(state, 1);
    const auto name = CheckedName(state, 2);
    const StrID pipe_id{pipeline};
    const StrID rule_id{name};
    const StrID owner{host.current_mod_id};
    auto& list = host.EnsureModRuntime(host.current_mod_id).registered_rules;
    const auto it = std::ranges::find_if(
        list, [&](const Host::SavedRule& r) { return r.pipe_id == pipe_id && r.rule_id == rule_id; });
    if (it == list.end()) {
        lua_pushboolean(state, 0);
        return 1;
    }
    if (!host.pending) {
        if (auto* pipe = host.world.Rules().find<LuauRuleContext>(pipe_id)) {
            (void)pipe->DetachRule(owner, rule_id);
        }
    }
    lua_unref(state, it->fn_ref);
    list.erase(it);
    lua_pushboolean(state, 1);
    return 1;
}

bool ReadRuleParams(lua_State* state, int index, LuauRuleContext& ctx) {
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING || lua_type(state, -1) != LUA_TNUMBER) {
            lua_pop(state, 2);
            return false;
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(state, -2, &klen);
        const f64 num = lua_tonumber(state, -1);
        if (klen == 0 || StrView{kraw, klen}.contains('\0') || !std::isfinite(num)) {
            lua_pop(state, 2);
            return false;
        }
        ctx.params.insert_or_assign(StrView{kraw, klen}, num);
        lua_pop(state, 1);
    }
    return true;
}

int RulesExecute(lua_State* state) {
    auto& host = *GetHost(state);
    const auto pipeline = CheckedName(state, 1);
    f64 initial_value = 0.0;
    if (!ReadNumber(state, 2, initial_value)) luaL_error(state, "rules.execute value must be a finite number");
    constexpr int kTagArgIdx = 3;
    constexpr int kParamsArgIdx = 4;
    StrView tag{};
    if (!lua_isnoneornil(state, kTagArgIdx)) {
        luaL_checktype(state, kTagArgIdx, LUA_TSTRING);
        usize tlen = 0;
        const char* traw = lua_tolstring(state, kTagArgIdx, &tlen);
        tag = StrView{traw, tlen};
    }
    const StrID pipe_id{pipeline};
    auto& registry = host.world.Rules();
    if (!registry.Accepts<LuauRuleContext>(pipe_id)) {
        luaL_error(state, "rules.execute pipeline context type mismatch");
    }
    auto& pipe = registry.GetOrCreate<LuauRuleContext>(pipe_id);
    if (pipe.Dispatching()) {
        luaL_error(state, "rules.execute cannot re-enter a dispatching pipeline");
    }
    auto& frame = host.world.FrameArena().Current();
    core::ArenaScope scope{frame};
    LuauRuleContext ctx{};
    ctx.value = initial_value;
    ctx.tag.BindArena(&frame);
    ctx.params.BindArena(&frame);
    ctx.tag.assign(tag);
    if (!lua_isnoneornil(state, kParamsArgIdx)) {
        luaL_checktype(state, kParamsArgIdx, LUA_TTABLE);
        if (!ReadRuleParams(state, kParamsArgIdx, ctx)) {
            luaL_error(state, "rules.execute params must map non-empty strings to finite numbers");
        }
    }
    const bool completed = pipe.Execute(ctx);
    lua_pushnumber(state, ctx.value);
    lua_pushboolean(state, completed ? 0 : 1);
    return 2;
}

} // namespace

} // namespace sim

namespace sim::internal {

void RegisterLuauRules(lua_State* state, Host* host) {
    PushLibTable(state, host, "rules",
                 {{"add", &RulesAdd},
                  {"remove", &RulesRemove},
                  {"execute", &RulesExecute},
                  {"param", &RulesParam},
                  {"tag", &RulesTag}});
}

} // namespace sim::internal

namespace sim {} // namespace sim
