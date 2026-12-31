#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <bit>
#include <charconv>
#include <cmath>
#include <limits>
#include <span>

namespace sim::internal {

namespace {

constexpr u8 kStorageVersion = 1u;
constexpr u32 kMaxStorageDepth = 256u;
constexpr int kMaxPreallocTableHint = 4096;
constexpr usize kMinTableEntryBytes = 5u;
constexpr usize kMinKvEntryBytes = 8u;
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

bool AppendBytesChecked(std::vector<core::byte>& out, ByteSpan data, Str& err) {
    const auto next = core::CheckedAdd(out.size(), data.size());
    if (!next) {
        err = "storage exceeds addressable size";
        return false;
    }
    out.insert(out.end(), data.begin(), data.end());
    return true;
}

bool AppendU8Checked(std::vector<core::byte>& out, u8 val, Str& err) {
    if (out.size() == out.max_size()) {
        err = "storage exceeds addressable size";
        return false;
    }
    out.push_back(static_cast<core::byte>(val));
    return true;
}

template <class T> bool AppendLeChecked(std::vector<core::byte>& out, T val, Str& err) {
    const auto next = core::CheckedAdd(out.size(), sizeof(T));
    if (!next) {
        err = "storage exceeds addressable size";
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
    return AppendLeChecked(out, *len, err) &&
           AppendBytesChecked(out, std::as_bytes(std::span{text.data(), text.size()}), err);
}

struct EncodeContext {
    std::vector<core::byte>& out;
    ankerl::unordered_dense::set<const void*> ancestors{};
    u32 node_count = 0u;
    Str err{};
};

bool EncodeStorageValue(lua_State* l, int idx, u32 depth, EncodeContext& ctx);

bool EncodeStorageTable(lua_State* l, int abs_idx, u32 depth, bool force_table, EncodeContext& ctx) {
    const void* ptr = lua_topointer(l, abs_idx);
    if (!ctx.ancestors.insert(ptr).second) {
        ctx.err = "storage cannot contain cyclic table references";
        return false;
    }
    auto guard = core::raii::MakeScopeExit([&] { ctx.ancestors.erase(ptr); });
    bool is_array = false;
    int array_len = 0;
    if (!ClassifyLuaTable(l, abs_idx, false, false, "storage", is_array, array_len, ctx.err)) return false;
    if (force_table) is_array = false;

    lua_checkstack(l, kLuaStackHeadroom);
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
            PushStrView(l, key);
            lua_rawget(l, abs_idx);
            ok = EncodeStorageValue(l, lua_gettop(l), depth + 1u, ctx);
            lua_pop(l, 1);
        }
    }
    return ok;
}

bool EncodeStorageValue(lua_State* l, int idx, u32 depth, EncodeContext& ctx) {
    if (depth > kMaxStorageDepth) {
        ctx.err = "storage nesting exceeds safety depth (256)";
        return false;
    }
    ++ctx.node_count;
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int vt = lua_type(l, abs_idx);
    if (vt == LUA_TNIL) return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Nil), ctx.err);
    if (vt == LUA_TBOOLEAN) {
        return AppendU8Checked(
            ctx.out, static_cast<u8>(lua_toboolean(l, abs_idx) != 0 ? StorageTag::BoolTrue : StorageTag::BoolFalse),
            ctx.err);
    }
    if (vt == LUA_TNUMBER) {
        const f64 n = lua_tonumber(l, abs_idx);
        if (!std::isfinite(n)) {
            ctx.err = "storage numbers must be finite";
            return false;
        }
        return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::Number), ctx.err) &&
               AppendLeChecked(ctx.out, std::bit_cast<u64>((n == 0.0) ? 0.0 : n), ctx.err);
    }
    if (vt == LUA_TSTRING) {
        usize len = 0;
        const char* raw = lua_tolstring(l, abs_idx, &len);
        return AppendU8Checked(ctx.out, static_cast<u8>(StorageTag::String), ctx.err) &&
               AppendStrChecked(ctx.out, StrView{raw, len}, ctx.err);
    }
    if (vt == LUA_TTABLE) return EncodeStorageTable(l, abs_idx, depth, false, ctx);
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
    if (!count || static_cast<usize>(*count) > reader.Remaining()) return false;
    lua_checkstack(l, kLuaStackHeadroom);
    lua_createtable(l, static_cast<int>(std::min<u32>(*count, static_cast<u32>(kMaxPreallocTableHint))), 0);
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
    if (!count || static_cast<usize>(*count) > reader.Remaining() / kMinTableEntryBytes) return false;
    lua_checkstack(l, kLuaStackHeadroom);
    if (push_new) {
        lua_createtable(l, 0, static_cast<int>(std::min<u32>(*count, static_cast<u32>(kMaxPreallocTableHint))));
    }
    Str prev_key;
    bool has_prev = false;
    for (u32 i = 0u; i < *count; ++i) {
        StrView key{};
        if (!ReadCodecStr(reader, key) || (has_prev && key <= prev_key)) {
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
        constexpr int kLuaTableRawSetIdx = -3;
        lua_rawset(l, kLuaTableRawSetIdx);
    }
    return true;
}

bool DecodeStorageValue(lua_State* l, core::ByteReader& reader, u32 depth, u32& node_count) {
    if (depth > kMaxStorageDepth) return false;
    ++node_count;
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

} // namespace

Str EncodeLegacyKv(const SaveKvEntries& entries) {
    std::vector<const SaveKvEntries::value_type*> sorted;
    sorted.reserve(entries.size());
    for (const auto& pair : entries) sorted.push_back(&pair);
    std::ranges::sort(sorted, {}, &SaveKvEntries::value_type::first);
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

bool DecodeLegacyKv(ByteSpan blob, SaveKvEntries& output) {
    StrView text{reinterpret_cast<const char*>(blob.data()), blob.size()};
    SaveKvEntries entries;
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

bool EncodeVersionedStorage(lua_State* l, int storage_idx, const SaveKvEntries& kv, std::vector<core::byte>& out,
                            Str& err) {
    EncodeContext ctx{out};
    bool ok = AppendLeChecked(out, kStorageMagic, ctx.err) && AppendU8Checked(out, kStorageVersion, ctx.err);
    std::vector<const SaveKvEntries::value_type*> sorted_kv;
    sorted_kv.reserve(kv.size());
    for (const auto& pair : kv) sorted_kv.push_back(&pair);
    std::ranges::sort(sorted_kv, {}, &SaveKvEntries::value_type::first);
    ok = ok && AppendLeChecked(out, static_cast<u32>(sorted_kv.size()), ctx.err);
    for (const auto* pair : sorted_kv) {
        if (!ok) break;
        ok = AppendStrChecked(out, pair->first, ctx.err) && AppendStrChecked(out, pair->second, ctx.err);
    }
    if (ok) ok = EncodeStorageTable(l, storage_idx, 0u, true, ctx);
    if (!ok) err = ctx.err.empty() ? Str("storage serialization failed") : std::move(ctx.err);
    return ok;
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

bool DecodeVersionedStorage(lua_State* l, ByteSpan blob, SaveKvEntries& out_kv, int storage_ref) {
    core::ByteReader reader{blob};
    const auto magic = reader.Le<u32>();
    const auto version = reader.Le<u8>();
    if (!magic || *magic != kStorageMagic || !version || *version != kStorageVersion) return false;

    const auto kv_count = reader.Le<u32>();
    if (!kv_count || static_cast<usize>(*kv_count) > reader.Remaining() / kMinKvEntryBytes) return false;
    SaveKvEntries kv;
    for (u32 i = 0u; i < *kv_count; ++i) {
        StrView k{};
        StrView v{};
        if (!ReadCodecStr(reader, k) || !ReadCodecStr(reader, v) || !kv.emplace(k, v).second) return false;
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

bool StorageDiffersFromKv(lua_State* l, int abs_idx, const SaveKvEntries& kv) {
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
    if (!seen.insert(lua_topointer(l, abs_idx)).second) return;
    if (!readonly) lua_setreadonly(l, abs_idx, 0);
    lua_checkstack(l, kLuaStackHeadroom);
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        if (lua_istable(l, -1)) SetTableReadOnlyRecursive(l, lua_gettop(l), readonly, seen);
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

} // namespace sim::internal
