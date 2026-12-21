#include <engine/core/log.hpp>
#include <foundation/io/vfs.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace engine::sim {

namespace {

void* luau_quota_alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* impl = static_cast<LuauHost::Impl*>(ud);
    if (nsize == 0) {
        if (ptr != nullptr) {
            if (impl->bytes_allocated >= osize) {
                impl->bytes_allocated -= osize;
            } else {
                impl->bytes_allocated = 0;
            }
            std::free(ptr);
        }
        return nullptr;
    }

    const usize old_bytes = ptr != nullptr ? osize : 0u;
    if (nsize > old_bytes) {
        const usize delta = nsize - old_bytes;
        if (delta > impl->quotas.max_memory_bytes || impl->bytes_allocated > impl->quotas.max_memory_bytes - delta) {
            return nullptr;
        }
    }

    void* mem = std::realloc(ptr, nsize);
    if (mem == nullptr) return nullptr;

    if (nsize >= old_bytes) {
        impl->bytes_allocated += (nsize - old_bytes);
    } else {
        const usize shrink = old_bytes - nsize;
        impl->bytes_allocated = impl->bytes_allocated >= shrink ? (impl->bytes_allocated - shrink) : 0u;
    }
    return mem;
}

void luau_interrupt_cb(lua_State* L, int gc) {
    if (gc >= 0) return;
    auto* impl = static_cast<LuauHost::Impl*>(lua_getthreaddata(L));
    if (impl == nullptr || !impl->interrupt_armed) return;
    if (++impl->interrupt_ticks > impl->quotas.max_interrupt_ticks) {
        luaL_error(L, "luau instruction quota exceeded");
    }
}

int luau_safe_require(lua_State* L) {
    size_t len = 0;
    const char* raw = luaL_checklstring(L, 1, &len);
    const StrView path{raw, len};
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.contains("..") || path.contains(':')) {
        luaL_error(L, "sandbox: blocked unsafe require path");
    }
    luaL_error(L, "sandbox: module not found");
}

Expected<void, LuauError> check_script_size(StrView label, StrView source, usize max_bytes) {
    if (source.size() <= max_bytes) return {};
    return std::unexpected(LuauError{Str(label) + ": script too large"});
}

Str serialize_kv_blob(const ankerl::unordered_dense::map<Str, Str>& kv) {
    std::ostringstream oss;
    for (const auto& [k, v] : kv) {
        oss << k.size() << ':' << k << v.size() << ':' << v << '\n';
    }
    return oss.str();
}

void deserialize_kv_blob(ByteSpan blob, ankerl::unordered_dense::map<Str, Str>& out) {
    out.clear();
    const StrView sv{reinterpret_cast<const char*>(blob.data()), blob.size()};
    usize pos = 0;
    usize entries = 0;
    const usize max_entries = sv.size() / 4u + 1u;
    while (pos < sv.size() && entries < max_entries) {
        auto read_len_str = [&](Str& dst) -> bool {
            const usize colon = sv.find(':', pos);
            if (colon == StrView::npos || colon == pos) return false;
            const usize after_colon = colon + 1u;
            const usize remaining = sv.size() - after_colon;
            usize len = 0;
            for (usize i = pos; i < colon; ++i) {
                if (sv[i] < '0' || sv[i] > '9') return false;
                const auto digit = static_cast<usize>(sv[i] - '0');
                if (len > (remaining - digit) / 10u) return false;
                len = len * 10u + digit;
            }
            if (len > remaining) return false;
            pos = after_colon;
            dst.assign(sv.data() + pos, len);
            pos += len;
            return true;
        };

        Str key;
        Str val;
        if (!read_len_str(key) || !read_len_str(val)) break;
        if (pos < sv.size() && sv[pos] == '\n') ++pos;
        out.insert_or_assign(std::move(key), std::move(val));
        ++entries;
    }
}

} // namespace

// --- PrototypeDb ---

StrView PrototypeRecord::writer(StrView field) const {
    if (writers.empty()) return {};
    if (auto edit = edits.find(Str(field)); edit != edits.end()) return writers.at(edit->second);
    return replacement ? writers.at(*replacement) : writers.back();
}

void PrototypeDb::upsert(PrototypeRecord record, StrView writer) {
    if (frozen_ || record.category.empty() || record.id.empty()) return;
    auto& dst = categories_[record.category][record.id];
    if (!writer.empty()) {
        record.writers = std::move(dst.writers);
        if (record.writers.empty() || record.writers.back() != writer) record.writers.emplace_back(writer);
        record.replacement = record.writers.size() - 1;
    }
    dst = std::move(record);
}

bool PrototypeDb::patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer) {
    if (frozen_) return false;
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return false;
    const auto it = cat_it->second.find(Str(id));
    if (it == cat_it->second.end()) return false;

    PrototypeRecord& dst = it->second;
    // A later data phase can change the type. Only the last value reaches schema validation.
    const auto apply = [&](const auto& values, auto& target, auto& first, auto& second) {
        for (const auto& [key, value] : values) {
            if (!writer.empty()) {
                if (dst.writers.empty() || dst.writers.back() != writer) dst.writers.emplace_back(writer);
                dst.edits.insert_or_assign(key, dst.writers.size() - 1);
            }
            first.erase(key);
            second.erase(key);
            target.insert_or_assign(key, value);
        }
    };
    apply(delta.numbers, dst.numbers, dst.strings, dst.flags);
    apply(delta.strings, dst.strings, dst.numbers, dst.flags);
    apply(delta.flags, dst.flags, dst.numbers, dst.strings);
    return true;
}

bool PrototypeDb::remove(StrView category, StrView id) {
    if (frozen_) return false;
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return false;
    return cat_it->second.erase(Str(id)) > 0;
}

const PrototypeRecord* PrototypeDb::find(StrView category, StrView id) const noexcept {
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return nullptr;
    const auto it = cat_it->second.find(Str(id));
    return it != cat_it->second.end() ? &it->second : nullptr;
}

usize PrototypeDb::count(StrView category) const noexcept {
    const auto cat_it = categories_.find(Str(category));
    return cat_it != categories_.end() ? cat_it->second.size() : 0u;
}

std::vector<Str> PrototypeDb::categories() const {
    std::vector<Str> keys;
    keys.reserve(categories_.size());
    for (const auto& [category, _] : categories_) keys.push_back(category);
    std::ranges::sort(keys);
    return keys;
}

std::vector<Str> PrototypeDb::ids(StrView category) const {
    std::vector<Str> keys;
    const auto it = categories_.find(Str(category));
    if (it == categories_.end()) return keys;
    keys.reserve(it->second.size());
    for (const auto& [id, _] : it->second) keys.push_back(id);
    std::ranges::sort(keys);
    return keys;
}

usize PrototypeDb::total_count() const noexcept {
    usize total = 0;
    for (const auto& [_, map] : categories_) {
        total += map.size();
    }
    return total;
}

void PrototypeDb::clear() {
    frozen_ = false;
    categories_.clear();
}

// --- LuauHost::Impl ---

void push_lib_table(lua_State* state, LuauHost::Impl* host, cstr name, LuauLibrary functions) {
    lua_createtable(state, 0, static_cast<int>(functions.size()));
    for (const auto& [key, fn] : functions) {
        lua_pushlightuserdata(state, host);
        lua_pushcclosure(state, fn, key, 1);
        lua_setfield(state, -2, key);
    }
    lua_setglobal(state, name);
}

LuauHost::Impl::Impl(SimWorld& w, LuauQuotas q) : world(w), quotas(q) {
    L = lua_newstate(&luau_quota_alloc, this);
    if (L == nullptr) {
        return;
    }
    lua_setthreaddata(L, this);
    lua_callbacks(L)->interrupt = &luau_interrupt_cb;

    luaL_openlibs(L);

    // Strip any unsafe or host-escaping globals before sandboxing.
    for (const char* blocked : {"os", "io", "dofile", "loadfile", "load", "loadstring", "collectgarbage", "debug"}) {
        lua_pushnil(L);
        lua_setglobal(L, blocked);
    }

    // Install capability-gated safe require that rejects path traversal.
    lua_pushcfunction(L, &luau_safe_require, "require");
    lua_setglobal(L, "require");

    register_luau_ecs_bridge(L, this);
    register_luau_mod_bridge(L, this);
    register_luau_callbacks(L, this);

    // Freeze shared globals and protect metatables.
    luaL_sandbox(L);
}

LuauHost::Impl::~Impl() {
    if (alive_token) {
        alive_token->store(false, std::memory_order_release);
    }
    event_bridge.reset();
    // saves.set writes through to the world. Teardown must not overwrite a restored snapshot.
    for (auto& [mod_id, rt] : mods) {
        detach_mod_hooks(mod_id, rt);
        unref_mod_runtime(rt);
    }
    event_handlers.clear();
    mods.clear();

    if (L != nullptr) {
        lua_close(L);
        L = nullptr;
    }
}

void LuauHost::Impl::load_mod_save_from_world(StrView mod_id, ModRuntime& rt) {
    if (auto blob = world.mod_saves().get(mod_id)) {
        deserialize_kv_blob(*blob, rt.save_kv);
    }
}

void LuauHost::Impl::persist_single_mod_save(StrView mod_id, const ModRuntime& rt) {
    if (rt.save_kv.empty()) return;
    const Str encoded = serialize_kv_blob(rt.save_kv);
    world.mod_saves().set(mod_id, ByteSpan{reinterpret_cast<const byte*>(encoded.data()), encoded.size()});
}

bool LuauHost::Impl::callbacks_live() const noexcept {
    return callback_dispatch_depth != 0 || world.dispatching();
}

u64 LuauHost::Impl::system_order_for(ModRuntime& rt) noexcept {
    if (rt.system_order == 0) {
        rt.system_order = next_system_order++;
        if (next_system_order == 0) next_system_order = 1;
    }
    return rt.system_order;
}

void LuauHost::Impl::add_event_handler(StrId event_id, EventHandlerRef handler) {
    auto& list = event_handlers[event_id];
    const auto pos = std::ranges::find_if(list, [&](const EventHandlerRef& existing) {
        return existing.mod_order > handler.mod_order ||
               (existing.mod_order == handler.mod_order && existing.seq > handler.seq);
    });
    list.insert(pos, std::move(handler));
}

void LuauHost::Impl::detach_mod_hooks(StrView mod_id, const ModRuntime& rt) {
    const StrId owner{mod_id};
    for (const SavedSystemOverride& override : rt.system_overrides) {
        world.scheduler().retire_override(override.id, owner);
    }
    for (const SavedSystem& sys : rt.registered_systems) {
        world.scheduler().retire_system(sys.id);
    }

    for (const SavedRule& rule : rt.registered_rules) {
        if (auto* pipe = world.rules().find<LuauRuleContext>(rule.pipe_id)) {
            (void)pipe->detach_rule(rule.owner, rule.rule_id);
        }
    }

    for (auto it = event_handlers.begin(); it != event_handlers.end();) {
        std::erase_if(it->second, [mod_id](const EventHandlerRef& h) { return h.mod_id == mod_id; });
        if (it->second.empty()) {
            it = event_handlers.erase(it);
        } else {
            ++it;
        }
    }
}

void LuauHost::Impl::reattach_mod_hooks(StrView mod_id, ModRuntime& rt) {
    std::vector<StrId> failed_base;
    for (const SavedSystem& sys : rt.registered_systems) {
        if (!world.scheduler().try_register_system(sys.phase, sys.id, sys.fn, sys.priority)) {
            failed_base.push_back(sys.id);
        }
    }

    if (!rt.system_overrides.empty()) {
        const StrId owner{mod_id};
        const u64 order = system_order_for(rt);
        for (const SavedSystemOverride& override : rt.system_overrides) {
            const bool blocked = std::ranges::find(failed_base, override.id) != failed_base.end();
            if (blocked) continue;
            (void)world.scheduler().restore_override(override.id, owner, order, override.replacement, override.enabled);
        }
    }

    for (const SavedRule& rule : rt.registered_rules) {
        auto* pipe = world.rules().try_get_or_create<LuauRuleContext>(rule.pipe_id);
        if (pipe == nullptr) continue;
        pipe->add_rule(rule.owner, rule.rule_id, rule.stage, rule.priority, rule.fn);
    }

    if (!rt.registered_events.empty()) {
        const Str mod_key(mod_id);
        const u64 order = system_order_for(rt);
        u64 seq = 0;
        for (const auto& [event_id, fn_ref] : rt.registered_events) {
            add_event_handler(event_id, EventHandlerRef{mod_key, fn_ref, order, seq++});
        }
    }
}

void LuauHost::Impl::unref_mod_runtime(ModRuntime& rt) const {
    if (!L) return;
    for (const auto& system : rt.registered_systems) lua_unref(L, system.fn_ref);
    for (const auto& layer : rt.system_overrides) lua_unref(L, layer.fn_ref);
    for (const auto& rule : rt.registered_rules) lua_unref(L, rule.fn_ref);
    for (const auto& event : rt.registered_events) lua_unref(L, event.second);
    for (const auto& option : rt.option_callbacks) lua_unref(L, option.second);
    rt.env_ref = lua_unref(L, rt.env_ref);
}

LuauHost::Impl::ModRuntime& LuauHost::Impl::mod_runtime(StrView mod_id) {
    if (const auto it = mods.find(mod_id); it != mods.end()) return it->second;
    return mods.try_emplace(Str(mod_id), ModRuntime{}).first->second;
}

int LuauHost::Impl::get_or_create_mod_env(StrView mod_id) {
    auto& rt = mod_runtime(mod_id);
    if (rt.env_ref == LUA_NOREF) {
        load_mod_save_from_world(mod_id, rt);
        lua_newtable(L);
        lua_newtable(L);
        lua_pushvalue(L, LUA_GLOBALSINDEX);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        rt.env_ref = lua_ref(L, -1);
        lua_pop(L, 1);
    }
    return rt.env_ref;
}

Expected<void, LuauError> LuauHost::Impl::compile_and_load_chunk(StrView chunk_name, StrView source) const {
    if (L == nullptr) {
        return std::unexpected(LuauError{"Luau VM not initialized"});
    }

    if (auto size = check_script_size(chunk_name, source, quotas.max_script_bytes); !size) return size;
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;

    size_t bytecode_size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &opts, &bytecode_size);
    if (bytecode == nullptr) {
        return std::unexpected(LuauError{"luau_compile returned null"});
    }

    const Str cname = "@" + Str(chunk_name);
    const int load_rc = luau_load(L, cname.c_str(), bytecode, bytecode_size, 0);
    std::free(bytecode);

    if (load_rc != 0) {
        const char* err = lua_tostring(L, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau load error")};
        lua_pop(L, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::run_loaded_chunk(StrView mod_id) {
    const int env_ref = get_or_create_mod_env(mod_id);
    lua_getref(L, env_ref);
    lua_setfenv(L, -2);

    if (invoke(mod_id, 0, 0) != 0) {
        const char* err = lua_tostring(L, -1);
        LuauError out{err != nullptr ? Str(err) : Str("luau runtime error")};
        lua_pop(L, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

Expected<void, LuauError> LuauHost::Impl::compile_and_run(StrView mod_id, StrView chunk_name, StrView source) {
    if (auto loaded = compile_and_load_chunk(chunk_name, source); !loaded) {
        return loaded;
    }
    return run_loaded_chunk(mod_id);
}

int LuauHost::Impl::call_lua_ref(StrView mod_id, int fn_ref, int nargs, int nresults, const LuauRuleContext* context) {
    if (!L || fn_ref == LUA_NOREF) return LUA_ERRRUN;
    const auto* previous = std::exchange(active_rule, context);
    ++callback_dispatch_depth;
    const int rc = invoke(mod_id, nargs, nresults);
    --callback_dispatch_depth;
    active_rule = previous;
    return rc;
}

int LuauHost::Impl::invoke(StrView mod_id, int nargs, int nresults) {
    const StrView prev_mod = current_mod_id;
    current_mod_id = mod_id;
    interrupt_ticks = 0;
    interrupt_armed = true;

    const int rc = lua_pcall(L, nargs, nresults, 0);

    interrupt_armed = false;
    current_mod_id = prev_mod;
    return rc;
}

// --- LuauHost public API ---

LuauHost::LuauHost(SimWorld& world, LuauQuotas quotas) : impl_(std::make_unique<Impl>(world, quotas)) {}

LuauHost::~LuauHost() = default;

void LuauHost::reset() {
    if (impl_->callbacks_live()) {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, "Luau reset rejected while callbacks are dispatching");
        return;
    }
    SimWorld* const world = &impl_->world;
    const LuauQuotas quotas = impl_->quotas;
    impl_.reset();
    impl_ = std::make_unique<Impl>(*world, quotas);
}

Expected<void, LuauError> LuauHost::eval_mod_chunk(StrView mod_id, StrView chunk_name, StrView source) {
    return impl_->compile_and_run(mod_id, chunk_name, source);
}

Expected<void, LuauError> LuauHost::run_stage1_data(Span<const ModScriptSet> ordered_mods) {
    // Stage 1a: data.luau across all packs in topological order
    for (const ModScriptSet& mod : ordered_mods) {
        if (!mod.data_luau.empty()) {
            if (auto r = impl_->compile_and_run(mod.mod_id, mod.mod_id + "/data.luau", mod.data_luau); !r) {
                return r;
            }
        }
    }
    // Stage 1b: data-updates.luau across all packs in topological order
    for (const ModScriptSet& mod : ordered_mods) {
        if (!mod.data_updates_luau.empty()) {
            if (auto r = impl_->compile_and_run(mod.mod_id, mod.mod_id + "/data-updates.luau", mod.data_updates_luau);
                !r) {
                return r;
            }
        }
    }
    // Stage 1c: data-final-fixes.luau across all packs in topological order
    for (const ModScriptSet& mod : ordered_mods) {
        if (!mod.data_final_fixes_luau.empty()) {
            if (auto r = impl_->compile_and_run(mod.mod_id, mod.mod_id + "/data-final-fixes.luau",
                                                mod.data_final_fixes_luau);
                !r) {
                return r;
            }
        }
    }
    return {};
}

Expected<void, LuauError> LuauHost::run_stage2_control(Span<const ModScriptSet> ordered_mods) {
    for (const ModScriptSet& mod : ordered_mods) {
        if (!mod.control_luau.empty()) {
            if (auto r = impl_->compile_and_run(mod.mod_id, mod.mod_id + "/control.luau", mod.control_luau); !r) {
                return r;
            }
        }
    }
    persist_mod_saves();
    return {};
}

Expected<void, LuauError> LuauHost::Impl::replace_control(StrView mod_id) {
    auto& rt = mod_runtime(mod_id);
    const bool had_bridge = event_bridge.active();
    const u64 order = next_system_order;
    auto backup = std::move(rt);
    detach_mod_hooks(mod_id, backup);
    rt = {};
    rt.system_order = backup.system_order;
    rt.reload_generation = backup.reload_generation;

    LuauReload changes(world);
    pending = &changes;
    auto result = run_loaded_chunk(mod_id);
    pending = nullptr;
    if (result) {
        changes.commit();
        unref_mod_runtime(backup);
        ++rt.reload_generation;
        persist_single_mod_save(mod_id, rt);
        return {};
    }

    detach_mod_hooks(mod_id, rt);
    unref_mod_runtime(rt);
    changes.discard_rules();
    if (!had_bridge) event_bridge.reset();
    next_system_order = order;
    rt = std::move(backup);
    reattach_mod_hooks(mod_id, rt);
    return result;
}

Expected<void, LuauError> LuauHost::reload_mod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    if (impl_->callbacks_live() || impl_->pending) {
        return std::unexpected(LuauError{Str("cannot reload mod '") + key + "' while callbacks are dispatching"});
    }
    // The compiler checks syntax and the size budget before any live handlers are detached.
    auto result = impl_->compile_and_load_chunk(key + "/control.luau", new_control_source);
    if (result) result = impl_->replace_control(key);
    const Str error = result ? Str{} : result.error().message;
    if (result) {
        ENGINE_LOG_CH_INFO(core::LogChannel::HotReload, Str("reloaded Luau script: ") + key);
    } else {
        ENGINE_LOG_CH_WARN(core::LogChannel::HotReload, Str("Luau reload failed in ") + key + ": " + error);
    }
    impl_->world.event_bus().trigger<ScriptReloadedEvent>(
        ScriptReloadedEvent{key, reload_generation(key), result.has_value(), error});
    return result;
}

Expected<void, LuauError> LuauHost::reload_mod_from_file(StrView mod_id, const foundation::io::vfs& files,
                                                         StrView path) {
    if (impl_->callbacks_live()) {
        return std::unexpected(
            LuauError{Str("cannot reload mod '") + Str(mod_id) + "' while callbacks are dispatching"});
    }
    auto source = foundation::io::read_text(files, path, impl_->quotas.max_script_bytes);
    if (!source)
        return std::unexpected(LuauError{Str(path) + ": " + Str(foundation::io::vfs_error_name(source.error()))});
    return reload_mod(mod_id, *source);
}

u64 LuauHost::reload_generation(StrView mod_id) const noexcept {
    const auto it = impl_->mods.find(mod_id);
    if (it == impl_->mods.end()) return 0u;
    return it->second.reload_generation;
}

Opt<LuauError> LuauHost::take_rule_error() {
    auto& errors = impl_->rule_errors;
    if (errors.empty()) return {};
    Opt<LuauError> error = std::move(errors.front());
    errors.erase(errors.begin());
    return error;
}

std::vector<LuauOption> LuauHost::options(StrView mod_id) const {
    const auto it = impl_->mods.find(mod_id);
    if (it == impl_->mods.end()) return {};
    return it->second.options;
}

Expected<Str, LuauError> LuauHost::activate_option(StrView mod_id, StrView id, i32 value) {
    const auto mod = impl_->mods.find(mod_id);
    if (mod == impl_->mods.end()) return std::unexpected(LuauError{"Unknown mod"});
    const auto& rt = mod->second;
    const auto option = std::ranges::find(rt.options, id, &LuauOption::id);
    if (option == rt.options.end() || option->page()) return std::unexpected(LuauError{"Unknown control"});
    if (option->editable() && (value < option->minimum || value > option->maximum)) {
        return std::unexpected(LuauError{"Control value out of range"});
    }

    const auto callback = rt.option_callbacks.find(option->id);
    if (callback == rt.option_callbacks.end()) return Str{};
    auto* state = impl_->L;
    lua_getref(state, callback->second);
    if (option->kind == LuauOptionKind::Toggle) {
        lua_pushboolean(state, value != 0);
    } else if (option->editable()) {
        lua_pushinteger(state, value);
    }
    const int rc = impl_->call_lua_ref(mod_id, callback->second, option->editable() ? 1 : 0, 1);
    Str message;
    if (lua_type(state, -1) == LUA_TSTRING) message = lua_tostring(state, -1);
    lua_pop(state, 1);
    if (rc != 0) return std::unexpected(LuauError{message.empty() ? "Control callback failed" : message});
    return message;
}

void LuauHost::persist_mod_saves() {
    for (const auto& [mod_id, rt] : impl_->mods) {
        impl_->persist_single_mod_save(mod_id, rt);
    }
}

void LuauHost::restore_mod_saves() {
    for (auto& [mod_id, rt] : impl_->mods) {
        rt.save_kv.clear();
        impl_->load_mod_save_from_world(mod_id, rt);
    }
}

PrototypeDb& LuauHost::prototypes() noexcept {
    return impl_->prototypes;
}

const PrototypeDb& LuauHost::prototypes() const noexcept {
    return impl_->prototypes;
}

usize LuauHost::memory_used() const noexcept {
    return impl_->bytes_allocated;
}

} // namespace engine::sim
