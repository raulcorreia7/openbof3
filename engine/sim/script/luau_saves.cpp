#include "luau_internal.hpp"

#include <algorithm>
#include <charconv>
#include <span>

namespace sim {
namespace {

using Entries = ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>>;

Str Encode(const Entries& entries) {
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

bool ReadPart(StrView& text, StrView& value) {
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

bool Decode(ByteSpan blob, Entries& output) {
    StrView text{reinterpret_cast<const char*>(blob.data()), blob.size()};
    Entries entries;
    while (!text.empty()) {
        StrView key;
        StrView value;
        if (!ReadPart(text, key) || !ReadPart(text, value)) return false;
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

LuauHost::Impl::ModRuntime& LuauHost::Impl::EnsureModRuntime(StrView mod_id) {
    if (const auto it = mods.find(mod_id); it != mods.end()) return it->second;
    return mods.try_emplace(Str(mod_id), ModRuntime{}).first->second;
}

int LuauHost::Impl::GetOrCreateModEnv(StrView mod_id) {
    auto& rt = EnsureModRuntime(mod_id);
    if (rt.env_ref == LUA_NOREF) {
        LoadModSaveFromWorld(mod_id, rt);
        lua_newtable(l);
        lua_newtable(l);
        lua_pushvalue(l, LUA_GLOBALSINDEX);
        lua_setfield(l, -2, "__index");
        lua_setmetatable(l, -2);
        rt.env_ref = lua_ref(l, -1);
        lua_pop(l, 1);
        AttachHostTables(rt.env_ref);
    }
    return rt.env_ref;
}

void LuauHost::Impl::LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt) {
    rt.save_dirty = false;
    rt.save_kv.clear();
    const auto* saved = pending ? pending->restored : nullptr;
    auto blob = saved ? saved->get(mod_id) : std::nullopt;
    if (!blob) blob = world.ModSaves().get(mod_id);
    rt.save_valid = !blob || blob->empty() || Decode(*blob, rt.save_kv);
}

bool LuauHost::Impl::PersistSingleModSave(StrView mod_id, ModRuntime& rt) {
    if (!rt.save_valid || rt.save_kv.empty()) return false;
    auto& saves = world.ModSaves();
    const auto existing = saves.get(mod_id);
    if (!rt.save_dirty && existing) return false;
    const Str encoded = Encode(rt.save_kv);
    const auto bytes = std::as_bytes(std::span(encoded));
    rt.save_dirty = false;
    if (existing && std::ranges::equal(*existing, bytes)) return false;
    saves.Set(mod_id, bytes);
    ++save_revision;
    return true;
}

void LuauHost::PersistModSaves() {
    if (m_impl->pending) return;
    for (auto& [mod_id, rt] : m_impl->mods) {
        m_impl->PersistSingleModSave(mod_id, rt);
    }
}

void LuauHost::RestoreModSaves() {
    if (m_impl->pending) return;
    for (auto& [mod_id, rt] : m_impl->mods) {
        m_impl->LoadModSaveFromWorld(mod_id, rt);
    }
    ++m_impl->save_revision;
}

u64 LuauHost::SaveRevision() const noexcept {
    return m_impl->save_revision;
}
} // namespace sim
