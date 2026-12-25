#include "storage_codec.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace modding::detail {

namespace {

constexpr u8 kTagNil = 0u;
constexpr u8 kTagBool = 1u;
constexpr u8 kTagNumber = 2u;
constexpr u8 kTagString = 3u;
constexpr u8 kTagTable = 4u;
constexpr usize kMaxDepth = 32u;
constexpr u32 kU32Bytes = 4u;
constexpr u32 kU64Bytes = 8u;
constexpr u32 kBitsPerByte = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr int kLuaTableParentStackIdx = -3;

void WriteU8(std::vector<byte>& out, u8 v) {
    out.push_back(static_cast<byte>(v));
}

void WriteU32(std::vector<byte>& out, u32 v) {
    for (u32 i = 0; i < kU32Bytes; ++i) {
        out.push_back(static_cast<byte>((v >> (i * kBitsPerByte)) & kByteMask));
    }
}

void WriteF64(std::vector<byte>& out, f64 v) {
    const u64 bits = std::bit_cast<u64>(v);
    for (u32 i = 0; i < kU64Bytes; ++i) {
        out.push_back(static_cast<byte>((bits >> (i * kBitsPerByte)) & kByteMask));
    }
}

void WriteString(std::vector<byte>& out, StrView sv) {
    WriteU32(out, static_cast<u32>(sv.size()));
    const auto* ptr = reinterpret_cast<const byte*>(sv.data());
    out.insert(out.end(), ptr, ptr + sv.size());
}

struct Reader {
    ByteSpan data;
    usize pos = 0;

    [[nodiscard]] bool ReadU8(u8& out) noexcept {
        if (pos + 1u > data.size()) return false;
        out = static_cast<u8>(data[pos++]);
        return true;
    }

    [[nodiscard]] bool ReadU32(u32& out) noexcept {
        if (pos + kU32Bytes > data.size()) return false;
        u32 v = 0;
        for (u32 i = 0; i < kU32Bytes; ++i) {
            v |= static_cast<u32>(static_cast<u8>(data[pos + i])) << (i * kBitsPerByte);
        }
        pos += kU32Bytes;
        out = v;
        return true;
    }

    [[nodiscard]] bool ReadF64(f64& out) noexcept {
        if (pos + kU64Bytes > data.size()) return false;
        u64 bits = 0;
        for (u32 i = 0; i < kU64Bytes; ++i) {
            bits |= static_cast<u64>(static_cast<u8>(data[pos + i])) << (i * kBitsPerByte);
        }
        pos += kU64Bytes;
        out = std::bit_cast<f64>(bits);
        return true;
    }

    [[nodiscard]] bool ReadString(StrView& out) noexcept {
        u32 len = 0;
        if (!ReadU32(len) || pos + len > data.size()) return false;
        out = StrView{reinterpret_cast<const char*>(data.data() + pos), len};
        pos += len;
        return true;
    }
};

struct EncodedKey {
    bool is_string = false;
    f64 num_key = 0.0;
    Str str_key;
    std::vector<byte> val_bytes;
};

Expected<void, Str> EncodeValue(lua_State* l, int idx, std::vector<byte>& out, usize depth);

Expected<void, Str> EncodeTableEntries(lua_State* l, int abs_idx, std::vector<byte>& out, usize depth) {
    std::vector<EncodedKey> entries;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        EncodedKey entry{};
        const int kt = lua_type(l, -2);
        if (kt == LUA_TSTRING) {
            usize klen = 0;
            const char* ks = lua_tolstring(l, -2, &klen);
            entry.is_string = true;
            entry.str_key.assign(ks, klen);
        } else if (kt == LUA_TNUMBER) {
            entry.is_string = false;
            entry.num_key = lua_tonumber(l, -2);
        } else {
            lua_pop(l, 2);
            return std::unexpected(Str{"storage table keys must be string or number"});
        }
        auto val_ok = EncodeValue(l, -1, entry.val_bytes, depth + 1u);
        lua_pop(l, 1);
        if (!val_ok) {
            lua_pop(l, 1);
            return val_ok;
        }
        entries.push_back(std::move(entry));
    }

    std::ranges::sort(entries, [](const EncodedKey& a, const EncodedKey& b) {
        if (a.is_string != b.is_string) return !a.is_string;
        return a.is_string ? (a.str_key < b.str_key) : (a.num_key < b.num_key);
    });

    WriteU8(out, kTagTable);
    WriteU32(out, static_cast<u32>(entries.size()));
    for (const auto& e : entries) {
        if (e.is_string) {
            WriteU8(out, kTagString);
            WriteString(out, e.str_key);
        } else {
            WriteU8(out, kTagNumber);
            WriteF64(out, e.num_key);
        }
        out.insert(out.end(), e.val_bytes.begin(), e.val_bytes.end());
    }
    return {};
}

Expected<void, Str> EncodeValue(lua_State* l, int idx, std::vector<byte>& out, usize depth) {
    if (depth > kMaxDepth) return std::unexpected(Str{"storage nesting exceeds max depth"});
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int t = lua_type(l, abs_idx);
    if (t == LUA_TNIL) {
        WriteU8(out, kTagNil);
        return {};
    }
    if (t == LUA_TBOOLEAN) {
        WriteU8(out, kTagBool);
        WriteU8(out, lua_toboolean(l, abs_idx) != 0 ? 1u : 0u);
        return {};
    }
    if (t == LUA_TNUMBER) {
        const f64 n = lua_tonumber(l, abs_idx);
        if (!std::isfinite(n)) return std::unexpected(Str{"non-finite number in storage"});
        WriteU8(out, kTagNumber);
        WriteF64(out, n);
        return {};
    }
    if (t == LUA_TSTRING) {
        usize len = 0;
        const char* s = lua_tolstring(l, abs_idx, &len);
        WriteU8(out, kTagString);
        WriteString(out, StrView{s, len});
        return {};
    }
    if (t == LUA_TTABLE) return EncodeTableEntries(l, abs_idx, out, depth);
    return std::unexpected(Str{"unsupported storage value type: "} + lua_typename(l, t));
}

Expected<void, Str> DecodeValue(lua_State* l, Reader& r, usize depth);

Expected<void, Str> DecodeTableEntries(lua_State* l, Reader& r, usize depth) {
    u32 count = 0;
    if (!r.ReadU32(count)) return std::unexpected(Str{"truncated table length in storage"});
    lua_createtable(l, 0, static_cast<int>(count));
    for (u32 i = 0; i < count; ++i) {
        if (auto k = DecodeValue(l, r, depth + 1u); !k) {
            lua_pop(l, 1);
            return k;
        }
        if (auto v = DecodeValue(l, r, depth + 1u); !v) {
            lua_pop(l, 2);
            return v;
        }
        lua_rawset(l, kLuaTableParentStackIdx);
    }
    return {};
}

Expected<void, Str> DecodeValue(lua_State* l, Reader& r, usize depth) {
    if (depth > kMaxDepth) return std::unexpected(Str{"storage decode nesting exceeds max depth"});
    u8 tag = 0;
    if (!r.ReadU8(tag)) return std::unexpected(Str{"truncated storage payload"});
    if (tag == kTagNil) {
        lua_pushnil(l);
        return {};
    }
    if (tag == kTagBool) {
        u8 b = 0;
        if (!r.ReadU8(b)) return std::unexpected(Str{"truncated bool in storage"});
        lua_pushboolean(l, b != 0 ? 1 : 0);
        return {};
    }
    if (tag == kTagNumber) {
        f64 n = 0.0;
        if (!r.ReadF64(n)) return std::unexpected(Str{"truncated number in storage"});
        lua_pushnumber(l, n);
        return {};
    }
    if (tag == kTagString) {
        StrView s;
        if (!r.ReadString(s)) return std::unexpected(Str{"truncated string in storage"});
        lua_pushlstring(l, s.data(), s.size());
        return {};
    }
    if (tag == kTagTable) return DecodeTableEntries(l, r, depth);
    return std::unexpected(Str{"unknown storage value tag"});
}

void SetReadOnlyRec(lua_State* l, int idx, bool readonly, usize depth) {
    if (depth > kMaxDepth) return;
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    if (!lua_istable(l, abs_idx)) return;
    if (!readonly) lua_setreadonly(l, abs_idx, 0);
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        if (lua_istable(l, -1)) {
            SetReadOnlyRec(l, -1, readonly, depth + 1u);
        }
        lua_pop(l, 1);
    }
    if (readonly) lua_setreadonly(l, abs_idx, 1);
}

} // namespace

Expected<std::vector<byte>, Str> EncodeLuaTable(lua_State* l, int idx) {
    std::vector<byte> out;
    if (auto ok = EncodeValue(l, idx, out, 0u); !ok) return std::unexpected(std::move(ok.error()));
    return out;
}

Expected<void, Str> DecodeLuaTable(lua_State* l, ByteSpan data) {
    Reader r{data, 0u};
    if (auto ok = DecodeValue(l, r, 0u); !ok) return ok;
    if (r.pos != data.size()) {
        lua_pop(l, 1);
        return std::unexpected(Str{"trailing bytes in storage payload"});
    }
    if (!lua_istable(l, -1)) {
        lua_pop(l, 1);
        return std::unexpected(Str{"decoded storage root is not a table"});
    }
    return {};
}

void SetTableTreeReadOnly(lua_State* l, int idx, bool readonly) {
    SetReadOnlyRec(l, idx, readonly, 0u);
}

} // namespace modding::detail
