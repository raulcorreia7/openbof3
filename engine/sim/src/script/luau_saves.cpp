#include "luau_internal.hpp"

#include <algorithm>
#include <charconv>
#include <span>

namespace engine::sim {
namespace {

using Entries = ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>>;

Str encode(const Entries& entries) {
    std::vector<const Entries::value_type*> sorted;
    sorted.reserve(entries.size());
    for (const auto& pair : entries) sorted.push_back(&pair);
    std::ranges::sort(sorted, {}, &Entries::value_type::first);
    Str buffer;
    auto append = [&](StrView value) {
        buffer += std::to_string(value.size());
        buffer += ':';
        buffer += value;
    };
    for (const auto* pair : sorted) {
        append(pair->first);
        append(pair->second);
        buffer += '\n';
    }
    return buffer;
}

bool read_part(StrView& text, StrView& value) {
    if (text.empty()) return false;
    const auto* begin = text.data();
    const auto* end = begin + text.size();
    usize length{};
    const auto [pos, error] = std::from_chars(begin, end, length);
    if (error != std::errc{} || pos == end || *pos != ':') return false;
    text.remove_prefix(static_cast<usize>(pos - begin) + 1);
    if (length > text.size()) return false;
    value = text.substr(0, length);
    text.remove_prefix(length);
    return true;
}

bool decode(ByteSpan blob, Entries& output) {
    StrView text{reinterpret_cast<const char*>(blob.data()), blob.size()};
    Entries entries;
    while (!text.empty()) {
        StrView key;
        StrView value;
        if (!read_part(text, key) || !read_part(text, value)) return false;
        if (!text.empty()) {
            if (text.front() != '\n') return false;
            text.remove_prefix(1);
        }
        if (!entries.emplace(key, value).second) return false;
    }
    output = std::move(entries);
    return true;
}

} // namespace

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

void LuauHost::Impl::load_mod_save_from_world(StrView mod_id, ModRuntime& rt) {
    rt.save_dirty = false;
    rt.save_kv.clear();
    const auto* saved = pending ? pending->restored : nullptr;
    auto blob = saved ? saved->get(mod_id) : std::nullopt;
    if (!blob) blob = world.mod_saves().get(mod_id);
    rt.save_valid = !blob || blob->empty() || decode(*blob, rt.save_kv);
}

bool LuauHost::Impl::persist_single_mod_save(StrView mod_id, ModRuntime& rt) {
    if (!rt.save_valid || rt.save_kv.empty()) return false;
    auto& saves = world.mod_saves();
    const auto existing = saves.get(mod_id);
    if (!rt.save_dirty && existing) return false;
    const Str encoded = encode(rt.save_kv);
    const auto bytes = std::as_bytes(std::span(encoded));
    rt.save_dirty = false;
    if (existing && std::ranges::equal(*existing, bytes)) return false;
    saves.set(mod_id, bytes);
    ++save_revision;
    return true;
}

void LuauHost::persist_mod_saves() {
    if (impl_->pending) return;
    for (auto& [mod_id, rt] : impl_->mods) {
        impl_->persist_single_mod_save(mod_id, rt);
    }
}

void LuauHost::restore_mod_saves() {
    if (impl_->pending) return;
    for (auto& [mod_id, rt] : impl_->mods) {
        impl_->load_mod_save_from_world(mod_id, rt);
    }
    ++impl_->save_revision;
}

u64 LuauHost::save_revision() const noexcept {
    return impl_->save_revision;
}
} // namespace engine::sim
