#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <span>

namespace sim {
namespace {

using Entries = ankerl::unordered_dense::map<Str, Str, ModKeyHash, std::equal_to<>>;

constexpr u32 kStorageMagic = 0x4754534Cu; // "LSTG" little-endian
constexpr u8 kStorageVersion = 1u;
constexpr u32 kMaxStorageDepth = 16u;
constexpr u32 kMaxStorageNodes = 4096u;
constexpr usize kMaxStorageBytes = usize{256} * 1024u;
constexpr int kLuaStackHeadroom = 6;

enum class StorageTag : u8 {
    Nil = 0,
    BoolFalse = 1,
    BoolTrue = 2,
    Number = 3,
    String = 4,
    Array = 5,
    Table = 6,
};

Str EncodeLegacyKv(const Entries& entries) {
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

bool ReadLegacyPart(StrView& text, StrView& value) {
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

bool DecodeLegacyKv(ByteSpan blob, Entries& output) {
    if (blob.size() > kMaxStorageBytes) return false;
    StrView text{reinterpret_cast<const char*>(blob.data()), blob.size()};
    Entries entries;
    while (!text.empty()) {
        StrView key;
        StrView value;
        if (!ReadLegacyPart(text, key) || !ReadLegacyPart(text, value)) return false;
        if (!text.empty()) {
            if (text.front() != '\n') return false;
            text.remove_prefix(1);
        }
        if (!entries.emplace(key, value).second) return false;
    }
    output = std::move(entries);
    return true;
}

bool AppendBytesChecked(std::vector<core::byte>& out, ByteSpan data, Str& err) {
    const auto next = core::CheckedAdd(out.size(), data.size());
    if (!next || *next > kMaxStorageBytes) {
        err = "storage exceeds maximum serialized size (256 KiB)";
        return false;
    }
    out.insert(out.end(), data.begin(), data.end());
    return true;
}

bool AppendU8Checked(std::vector<core::byte>& out, u8 val, Str& err) {
    if (out.size() >= kMaxStorageBytes) {
        err = "storage exceeds maximum serialized size (256 KiB)";
        return false;
    }
    out.push_back(static_cast<core::byte>(val));
    return true;
}

template <class T> bool AppendLeChecked(std::vector<core::byte>& out, T val, Str& err) {
    const auto next = core::CheckedAdd(out.size(), sizeof(T));
    if (!next || *next > kMaxStorageBytes) {
        err = "storage exceeds maximum serialized size (256 KiB)";
        return false;
    }
    core::AppendLe(out, val);
    return true;
}

bool AppendStrChecked(std::vector<core::byte>& out, StrView text, Str& err) {
    const auto len = core::CheckedCast<u32>(text.size());
    if (!len) {
        err = "storage string too large";
        return false;
    }
    if (!AppendLeChecked(out, *len, err)) return false;
    return AppendBytesChecked(out, std::as_bytes(std::span{text.data(), text.size()}), err);
}

struct EncodeContext {
    std::vector<core::byte>& out;
    std::vector<const void*> ancestors{};
    u32 node_count = 0u;
    Str err{};
};

bool ClassifyStorageTable(lua_State* l, int abs_idx, bool& is_array, int& array_len, Str& err) {
    array_len = lua_objlen(l, abs_idx);
    int int_keys = 0;
    int str_keys = 0;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        const int kt = lua_type(l, -2);
        if (kt == LUA_TNUMBER) {
            const f64 key = lua_tonumber(l, -2);
            if (!std::isfinite(key) || key < 1.0 || key > static_cast<f64>(array_len) || std::trunc(key) != key) {
                lua_pop(l, 2);
                err = "storage array must use dense 1-based integer keys";
                return false;
            }
            ++int_keys;
        } else if (kt == LUA_TSTRING) {
            ++str_keys;
        } else {
            lua_pop(l, 2);
            err = "storage table keys must be strings or dense array indices";
            return false;
        }
        lua_pop(l, 1);
    }
    if (int_keys > 0 && str_keys > 0) {
        err = "storage table cannot mix array indices and string keys";
        return false;
    }
    if (int_keys > 0 && int_keys != array_len) {
        err = "storage array must be dense";
        return false;
    }
    is_array = (int_keys > 0 && str_keys == 0);
    return true;
}

bool EncodeStorageValue(lua_State* l, int idx, u32 depth, EncodeContext& ctx);

bool EncodeStorageTable(lua_State* l, int abs_idx, u32 depth, bool force_table, EncodeContext& ctx) {
    const void* ptr = lua_topointer(l, abs_idx);
    if (std::ranges::contains(ctx.ancestors, ptr)) {
        ctx.err = "storage cannot contain cyclic table references";
        return false;
    }
    bool is_array = false;
    int array_len = 0;
    if (!ClassifyStorageTable(l, abs_idx, is_array, array_len, ctx.err)) return false;
    if (force_table) is_array = false;

    ctx.ancestors.push_back(ptr);
    bool ok = true;
    if (is_array) {
        ok = AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Array), ctx.err) &&
             AppendLeChecked(ctx.out, static_cast<u32>(array_len), ctx.err);
        for (int i = 1; ok && i <= array_len; ++i) {
            lua_rawgeti(l, abs_idx, i);
            ok = EncodeStorageValue(l, lua_gettop(l), depth + 1u, ctx);
            lua_pop(l, 1);
        }
    } else {
        std::vector<Str> keys;
        lua_pushnil(l);
        while (lua_next(l, abs_idx) != 0) {
            usize klen = 0;
            const char* kraw = lua_tolstring(l, -2, &klen);
            keys.emplace_back(kraw, klen);
            lua_pop(l, 1);
        }
        std::ranges::sort(keys);
        ok = AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Table), ctx.err) &&
             AppendLeChecked(ctx.out, static_cast<u32>(keys.size()), ctx.err);
        for (const Str& key : keys) {
            if (!ok) break;
            ok = AppendStrChecked(ctx.out, key, ctx.err);
            if (!ok) break;
            lua_pushlstring(l, key.data(), key.size());
            lua_rawget(l, abs_idx);
            ok = EncodeStorageValue(l, lua_gettop(l), depth + 1u, ctx);
            lua_pop(l, 1);
        }
    }
    ctx.ancestors.pop_back();
    return ok;
}

bool EncodeStorageValue(lua_State* l, int idx, u32 depth, EncodeContext& ctx) {
    if (depth > kMaxStorageDepth) {
        ctx.err = "storage nesting exceeds maximum depth (16)";
        return false;
    }
    if (++ctx.node_count > kMaxStorageNodes) {
        ctx.err = "storage exceeds maximum node count (4096)";
        return false;
    }
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int vt = lua_type(l, abs_idx);
    if (vt == LUA_TNIL) return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Nil), ctx.err);
    if (vt == LUA_TBOOLEAN) {
        const auto tag = lua_toboolean(l, abs_idx) != 0 ? StorageTag::BoolTrue : StorageTag::BoolFalse;
        return AppendU8Checked(ctx.out, static_cast<u8>(tag), ctx.err);
    }
    if (vt == LUA_TNUMBER) {
        const f64 n = lua_tonumber(l, abs_idx);
        if (!std::isfinite(n)) {
            ctx.err = "storage numbers must be finite";
            return false;
        }
        const f64 norm = (n == 0.0) ? 0.0 : n;
        return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Number), ctx.err) &&
               AppendLeChecked(ctx.out, std::bit_cast<u64>(norm), ctx.err);
    }
    if (vt == LUA_TSTRING) {
        usize len = 0;
        const char* raw = lua_tolstring(l, abs_idx, &len);
        return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::String), ctx.err) &&
               AppendStrChecked(ctx.out, StrView{raw, len}, ctx.err);
    }
    if (vt == LUA_TTABLE) {
        return EncodeStorageTable(l, abs_idx, depth, false, ctx);
    }
    ctx.err = Str("storage cannot serialize value of type ") + lua_typename(l, vt);
    return false;
}

bool ReadCodecStr(core::ByteReader& reader, StrView& out) noexcept {
    const auto len = reader.Le<u32>();
    if (!len) return false;
    const auto slice = reader.Take(*len);
    if (!slice) return false;
    out = StrView{reinterpret_cast<const char*>(slice->data()), slice->size()};
    return true;
}

bool DecodeStorageValue(lua_State* l, core::ByteReader& reader, u32 depth, u32& node_count);

bool DecodeStorageArray(lua_State* l, core::ByteReader& reader, u32 depth, u32& node_count) {
    const auto count = reader.Le<u32>();
    if (!count || *count > kMaxStorageNodes) return false;
    lua_checkstack(l, kLuaStackHeadroom);
    lua_createtable(l, static_cast<int>(*count), 0);
    for (u32 i = 0u; i < *count; ++i) {
        if (!DecodeStorageValue(l, reader, depth + 1u, node_count)) {
            lua_pop(l, 1);
            return false;
        }
        lua_rawseti(l, -2, static_cast<int>(i + 1u));
    }
    return true;
}

bool DecodeStorageTable(lua_State* l, core::ByteReader& reader, u32 depth, u32& node_count, bool push_new) {
    const auto count = reader.Le<u32>();
    if (!count || *count > kMaxStorageNodes) return false;
    lua_checkstack(l, kLuaStackHeadroom);
    if (push_new) lua_createtable(l, 0, static_cast<int>(*count));
    Str prev_key;
    bool has_prev = false;
    for (u32 i = 0u; i < *count; ++i) {
        StrView key{};
        if (!ReadCodecStr(reader, key)) {
            if (push_new) lua_pop(l, 1);
            return false;
        }
        if (has_prev && key <= prev_key) {
            if (push_new) lua_pop(l, 1);
            return false;
        }
        prev_key.assign(key);
        has_prev = true;
        PushStrView(l, key);
        if (!DecodeStorageValue(l, reader, depth + 1u, node_count)) {
            lua_pop(l, push_new ? 2 : 1);
            return false;
        }
        constexpr int kTableIdx = -3;
        lua_rawset(l, kTableIdx);
    }
    return true;
}

bool DecodeStorageValue(lua_State* l, core::ByteReader& reader, u32 depth, u32& node_count) {
    if (depth > kMaxStorageDepth || ++node_count > kMaxStorageNodes) return false;
    const auto tag_raw = reader.Le<u8>();
    if (!tag_raw) return false;
    switch (static_cast<StorageTag>(*tag_raw)) {
    case StorageTag::Nil:
        lua_pushnil(l);
        return true;
    case StorageTag::BoolFalse:
        lua_pushboolean(l, 0);
        return true;
    case StorageTag::BoolTrue:
        lua_pushboolean(l, 1);
        return true;
    case StorageTag::Number: {
        const auto bits = reader.Le<u64>();
        if (!bits) return false;
        const f64 n = std::bit_cast<f64>(*bits);
        if (!std::isfinite(n)) return false;
        lua_pushnumber(l, n);
        return true;
    }
    case StorageTag::String: {
        StrView text{};
        if (!ReadCodecStr(reader, text)) return false;
        PushStrView(l, text);
        return true;
    }
    case StorageTag::Array:
        return DecodeStorageArray(l, reader, depth, node_count);
    case StorageTag::Table:
        return DecodeStorageTable(l, reader, depth, node_count, true);
    }
    return false;
}

void ClearLuaTable(lua_State* l, int abs_idx) {
    std::vector<int> key_refs;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        lua_pop(l, 1);
        key_refs.push_back(lua_ref(l, -1));
    }
    for (const int ref : key_refs) {
        lua_getref(l, ref);
        lua_pushnil(l);
        lua_rawset(l, abs_idx);
        lua_unref(l, ref);
    }
}

bool DecodeVersionedStorage(lua_State* l, ByteSpan blob, Entries& out_kv, int storage_ref) {
    if (blob.size() > kMaxStorageBytes) return false;
    core::ByteReader reader{blob};
    const auto magic = reader.Le<u32>();
    const auto version = reader.Le<u8>();
    if (!magic || *magic != kStorageMagic || !version || *version != kStorageVersion) return false;

    const auto kv_count = reader.Le<u32>();
    if (!kv_count || *kv_count > kMaxStorageNodes) return false;
    Entries kv;
    for (u32 i = 0u; i < *kv_count; ++i) {
        StrView k{};
        StrView v{};
        if (!ReadCodecStr(reader, k) || !ReadCodecStr(reader, v)) return false;
        if (!kv.emplace(k, v).second) return false;
    }
    const auto root_tag = reader.Le<u8>();
    if (!root_tag || static_cast<StorageTag>(*root_tag) != StorageTag::Table) return false;

    u32 nodes = 1u;
    lua_newtable(l);
    if (!DecodeStorageTable(l, reader, 0u, nodes, false) || reader.Remaining() != 0u) {
        lua_pop(l, 1);
        return false;
    }
    if (storage_ref != LUA_NOREF) {
        lua_getref(l, storage_ref);
        const int dst_idx = lua_gettop(l);
        const int src_idx = dst_idx - 1;
        ClearLuaTable(l, dst_idx);
        lua_pushnil(l);
        while (lua_next(l, src_idx) != 0) {
            lua_pushvalue(l, -2);
            lua_insert(l, -2);
            lua_rawset(l, dst_idx);
        }
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    out_kv = std::move(kv);
    return true;
}

bool StorageDiffersFromKv(lua_State* l, int abs_idx, const Entries& kv) {
    usize count = 0u;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        if (lua_type(l, -2) != LUA_TSTRING || lua_type(l, -1) != LUA_TSTRING) {
            lua_pop(l, 2);
            return true;
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(l, -2, &klen);
        usize vlen = 0;
        const char* vraw = lua_tolstring(l, -1, &vlen);
        const auto it = kv.find(StrView{kraw, klen});
        if (it == kv.end() || it->second != StrView{vraw, vlen}) {
            lua_pop(l, 2);
            return true;
        }
        ++count;
        lua_pop(l, 1);
    }
    return count != kv.size();
}

void SetTableReadOnlyRecursive(lua_State* l, int abs_idx, bool readonly,
                               ankerl::unordered_dense::set<const void*>& seen) {
    const void* ptr = lua_topointer(l, abs_idx);
    if (!seen.insert(ptr).second) return;
    if (!readonly) lua_setreadonly(l, abs_idx, 0);
    lua_checkstack(l, kLuaStackHeadroom);
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        if (lua_istable(l, -1)) {
            SetTableReadOnlyRecursive(l, lua_gettop(l), readonly, seen);
        }
        lua_pop(l, 1);
    }
    if (readonly) lua_setreadonly(l, abs_idx, 1);
}

int PushActiveStorageTable(lua_State* l, const LuauHost::Impl::ModRuntime& rt) {
    if (rt.env_ref != LUA_NOREF) {
        lua_getref(l, rt.env_ref);
        lua_rawgetfield(l, -1, "storage");
        lua_remove(l, -2);
        if (lua_istable(l, -1)) return lua_gettop(l);
        lua_pop(l, 1);
    }
    if (rt.storage_ref != LUA_NOREF) {
        lua_getref(l, rt.storage_ref);
        if (lua_istable(l, -1)) return lua_gettop(l);
        lua_pop(l, 1);
    }
    return 0;
}

} // namespace

LuauHost::Impl::ModRuntime& LuauHost::Impl::EnsureModRuntime(StrView mod_id) {
    if (const auto it = mods.find(mod_id); it != mods.end()) return it->second;
    return mods.try_emplace(Str(mod_id), ModRuntime{}).first->second;
}

int LuauHost::Impl::GetOrCreateModEnv(StrView mod_id) {
    auto& rt = EnsureModRuntime(mod_id);
    if (rt.env_ref == LUA_NOREF) {
        lua_newtable(l);
        lua_newtable(l);
        lua_pushvalue(l, LUA_GLOBALSINDEX);
        lua_setfield(l, -2, "__index");
        lua_setmetatable(l, -2);
        if (rt.storage_ref == LUA_NOREF) {
            lua_newtable(l);
            rt.storage_ref = lua_ref(l, -1);
            lua_setfield(l, -2, "storage");
        } else {
            lua_getref(l, rt.storage_ref);
            lua_setfield(l, -2, "storage");
        }
        rt.env_ref = lua_ref(l, -1);
        lua_pop(l, 1);
        LoadModSaveFromWorld(mod_id, rt);
        AttachHostTables(rt.env_ref);
    }
    return rt.env_ref;
}

void LuauHost::Impl::SetStorageReadOnly(int storage_ref, bool readonly) const {
    if (!l || storage_ref == LUA_NOREF) return;
    lua_getref(l, storage_ref);
    if (lua_istable(l, -1)) {
        ankerl::unordered_dense::set<const void*> seen;
        SetTableReadOnlyRecursive(l, lua_gettop(l), readonly, seen);
    }
    lua_pop(l, 1);
}

void LuauHost::Impl::LoadModSaveFromWorld(StrView mod_id, ModRuntime& rt) {
    rt.save_dirty = false;
    rt.has_structured_storage = false;
    rt.save_kv.clear();
    if (l && rt.storage_ref != LUA_NOREF) {
        lua_getref(l, rt.storage_ref);
        if (lua_istable(l, -1)) ClearLuaTable(l, lua_gettop(l));
        lua_pop(l, 1);
    }
    Opt<ByteSpan> blob;
    if (pending) {
        if (pending->restored) blob = pending->restored->get(mod_id);
        if (!blob) blob = pending->staged_saves.get(mod_id);
    }
    if (!blob) blob = world.ModSaves().get(mod_id);
    if (!blob || blob->empty()) {
        rt.save_valid = true;
        return;
    }
    if (blob->size() >= sizeof(u32) && core::ReadLe<u32>(*blob, 0u) == kStorageMagic) {
        rt.save_valid = l != nullptr && DecodeVersionedStorage(l, *blob, rt.save_kv, rt.storage_ref);
        rt.has_structured_storage = rt.save_valid;
        return;
    }
    rt.save_valid = DecodeLegacyKv(*blob, rt.save_kv);
    if (rt.save_valid && l && rt.storage_ref != LUA_NOREF) {
        lua_getref(l, rt.storage_ref);
        const int tbl_idx = lua_gettop(l);
        for (const auto& [k, v] : rt.save_kv) {
            lua_pushlstring(l, k.data(), k.size());
            lua_pushlstring(l, v.data(), v.size());
            lua_rawset(l, tbl_idx);
        }
        lua_pop(l, 1);
    }
}

Expected<std::vector<core::byte>, LuauError> LuauHost::Impl::EncodeModSave(StrView /*mod_id*/,
                                                                           const ModRuntime& rt) const {
    if (!rt.save_valid) return std::unexpected(LuauError{"Cannot overwrite a malformed mod save"});
    const int storage_idx = l ? PushActiveStorageTable(l, rt) : 0;
    const bool use_versioned =
        storage_idx != 0 && (rt.has_structured_storage || StorageDiffersFromKv(l, storage_idx, rt.save_kv));
    if (!use_versioned) {
        if (storage_idx != 0) lua_pop(l, 1);
        if (rt.save_kv.empty()) return std::vector<core::byte>{};
        const Str encoded = EncodeLegacyKv(rt.save_kv);
        const auto bytes = std::as_bytes(std::span(encoded));
        return std::vector<core::byte>(bytes.begin(), bytes.end());
    }
    std::vector<core::byte> out;
    EncodeContext ctx{out};
    bool ok = AppendLeChecked(out, kStorageMagic, ctx.err) && AppendU8Checked(out, kStorageVersion, ctx.err);
    std::vector<const Entries::value_type*> sorted_kv;
    sorted_kv.reserve(rt.save_kv.size());
    for (const auto& pair : rt.save_kv) sorted_kv.push_back(&pair);
    std::ranges::sort(sorted_kv, {}, &Entries::value_type::first);
    ok = ok && AppendLeChecked(out, static_cast<u32>(sorted_kv.size()), ctx.err);
    for (const auto* pair : sorted_kv) {
        if (!ok) break;
        ok = AppendStrChecked(out, pair->first, ctx.err) && AppendStrChecked(out, pair->second, ctx.err);
    }
    if (ok) ok = EncodeStorageTable(l, storage_idx, 0u, true, ctx);
    lua_pop(l, 1);
    if (!ok) return std::unexpected(LuauError{ctx.err.empty() ? Str("storage serialization failed") : ctx.err});
    return out;
}

Expected<void, LuauError> LuauHost::Impl::PersistSingleModSaveChecked(StrView mod_id, ModRuntime& rt) {
    if (!rt.save_valid) return {};
    auto encoded = EncodeModSave(mod_id, rt);
    if (!encoded) return std::unexpected(std::move(encoded.error()));
    if (encoded->empty() && !rt.has_structured_storage) return {};
    auto& saves = world.ModSaves();
    const auto existing = saves.get(mod_id);
    if (encoded->size() >= sizeof(u32) && core::ReadLe<u32>(ByteSpan{*encoded}, 0u) == kStorageMagic) {
        rt.has_structured_storage = true;
    }
    rt.save_dirty = false;
    if (existing && std::ranges::equal(*existing, *encoded)) return {};
    saves.Set(mod_id, ByteSpan{*encoded});
    ++save_revision;
    return {};
}

bool LuauHost::Impl::PersistSingleModSave(StrView mod_id, ModRuntime& rt) {
    const u64 before = save_revision;
    const auto res = PersistSingleModSaveChecked(mod_id, rt);
    (void)res;
    return save_revision != before;
}

void LuauHost::PersistModSaves() {
    if (m_impl->pending) return;
    for (auto& [mod_id, rt] : m_impl->mods) {
        const auto res = m_impl->PersistSingleModSaveChecked(mod_id, rt);
        (void)res;
    }
}

Expected<void, LuauError> LuauHost::TryPersistModSaves() {
    if (m_impl->pending) return std::unexpected(LuauError{"Cannot persist saves during staged activation"});
    for (auto& [mod_id, rt] : m_impl->mods) {
        if (auto res = m_impl->PersistSingleModSaveChecked(mod_id, rt); !res) return res;
    }
    return {};
}

Expected<std::vector<core::byte>, LuauError> LuauHost::SerializeModStorage(StrView mod_id) const {
    const auto it = m_impl->mods.find(mod_id);
    if (it == m_impl->mods.end()) return std::vector<core::byte>{};
    return m_impl->EncodeModSave(mod_id, it->second);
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
