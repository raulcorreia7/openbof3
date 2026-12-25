#include <engine/core/memory/arena.hpp>

#include "luau_vm_util.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <modding/prototype_store.hpp>
#include <utility>

namespace modding {

using core::VirtualArena;

namespace {

constexpr usize kMaxProtoDepth = 32u;

// Mutable staging tree used during Stage 1 before freezing into PrototypeStore's VirtualArena.
struct StagedValue;
struct StagedField {
    Str key;
    std::unique_ptr<StagedValue> value;
};

struct StagedValue {
    ProtoValueKind kind = ProtoValueKind::Nil;
    bool bool_val = false;
    i64 int_val = 0;
    f64 float_val = 0.0;
    Str str_val;
    std::vector<StagedValue> array_val;
    std::vector<StagedField> table_val;

    [[nodiscard]] bool Equals(const StagedValue& o) const noexcept {
        if (kind != o.kind) return false;
        switch (kind) {
        case ProtoValueKind::Nil:
            return true;
        case ProtoValueKind::Bool:
            return bool_val == o.bool_val;
        case ProtoValueKind::Int:
            return int_val == o.int_val;
        case ProtoValueKind::Float:
            return float_val == o.float_val;
        case ProtoValueKind::String:
            return str_val == o.str_val;
        case ProtoValueKind::Array:
            return EqualsArray(o.array_val);
        case ProtoValueKind::Table:
            return EqualsTable(o.table_val);
        }
        return false;
    }

    [[nodiscard]] bool EqualsArray(const std::vector<StagedValue>& other) const noexcept {
        if (array_val.size() != other.size()) return false;
        for (usize i = 0; i < array_val.size(); ++i) {
            if (!array_val[i].Equals(other[i])) return false;
        }
        return true;
    }

    [[nodiscard]] bool EqualsTable(const std::vector<StagedField>& other) const noexcept {
        if (table_val.size() != other.size()) return false;
        for (usize i = 0; i < table_val.size(); ++i) {
            if (table_val[i].key != other[i].key || !table_val[i].value->Equals(*other[i].value)) return false;
        }
        return true;
    }

    [[nodiscard]] const StagedValue* FindField(StrView key) const noexcept {
        if (kind != ProtoValueKind::Table) return nullptr;
        for (const auto& f : table_val) {
            if (f.key == key) return f.value.get();
        }
        return nullptr;
    }
};

struct StagedProto {
    Str category;
    Str id;
    Str source_mod;
    std::vector<StagedField> fields;
    ankerl::unordered_dense::map<Str, Str> field_writers;

    [[nodiscard]] const StagedValue* FindField(StrView key) const noexcept {
        for (const auto& f : fields) {
            if (f.key == key) return f.value.get();
        }
        return nullptr;
    }

    [[nodiscard]] StrView WriterOf(StrView field) const noexcept {
        if (const auto it = field_writers.find(Str(field)); it != field_writers.end()) return it->second;
        return source_mod;
    }
};

using StagedCategoryMap = ankerl::unordered_dense::map<Str, StagedProto>;
using StagedRawMap = ankerl::unordered_dense::map<Str, StagedCategoryMap>;

[[nodiscard]] bool IsExactInt64(f64 num) noexcept {
    constexpr f64 kMinI64 = static_cast<f64>(std::numeric_limits<i64>::min());
    return std::isfinite(num) && num >= kMinI64 && num < -kMinI64 && std::trunc(num) == num;
}

[[nodiscard]] bool IsDenseArrayTable(lua_State* l, int idx, int& out_len) {
    const int n = lua_objlen(l, idx);
    int total = 0;
    lua_pushnil(l);
    while (lua_next(l, idx) != 0) {
        if (lua_type(l, -2) != LUA_TNUMBER) {
            lua_pop(l, 2);
            return false;
        }
        const f64 k = lua_tonumber(l, -2);
        if (k < 1.0 || k > static_cast<f64>(n) || std::trunc(k) != k) {
            lua_pop(l, 2);
            return false;
        }
        ++total;
        lua_pop(l, 1);
    }
    out_len = n;
    return n > 0 && total == n;
}

Expected<StagedValue, Str> ReadLuaValue(lua_State* l, int idx, usize depth);

Expected<StagedValue, Str> ReadLuaTableValue(lua_State* l, int abs_idx, usize depth) {
    StagedValue val{};
    int arr_len = 0;
    if (IsDenseArrayTable(l, abs_idx, arr_len)) {
        val.kind = ProtoValueKind::Array;
        val.array_val.reserve(static_cast<usize>(arr_len));
        for (int i = 1; i <= arr_len; ++i) {
            lua_rawgeti(l, abs_idx, i);
            auto elem = ReadLuaValue(l, -1, depth + 1u);
            lua_pop(l, 1);
            if (!elem) return elem;
            val.array_val.push_back(std::move(*elem));
        }
        return val;
    }
    val.kind = ProtoValueKind::Table;
    lua_pushnil(l);
    while (lua_next(l, abs_idx) != 0) {
        if (lua_type(l, -2) != LUA_TSTRING) {
            lua_pop(l, 2);
            return std::unexpected(Str{"prototype table keys must be strings"});
        }
        usize klen = 0;
        const char* kraw = lua_tolstring(l, -2, &klen);
        auto child = ReadLuaValue(l, -1, depth + 1u);
        lua_pop(l, 1);
        if (!child) {
            lua_pop(l, 1);
            return child;
        }
        val.table_val.push_back(StagedField{Str{kraw, klen}, std::make_unique<StagedValue>(std::move(*child))});
    }
    std::ranges::sort(val.table_val, {}, &StagedField::key);
    return val;
}

Expected<StagedValue, Str> ReadLuaValue(lua_State* l, int idx, usize depth) {
    if (depth > kMaxProtoDepth) return std::unexpected(Str{"prototype nesting exceeds max depth"});
    const int abs_idx = idx < 0 ? (lua_gettop(l) + idx + 1) : idx;
    const int t = lua_type(l, abs_idx);
    StagedValue val{};
    if (t == LUA_TNIL) return val;
    if (t == LUA_TBOOLEAN) {
        val.kind = ProtoValueKind::Bool;
        val.bool_val = (lua_toboolean(l, abs_idx) != 0);
        return val;
    }
    if (t == LUA_TNUMBER) {
        const f64 num = lua_tonumber(l, abs_idx);
        if (!std::isfinite(num)) return std::unexpected(Str{"non-finite number in prototype"});
        if (IsExactInt64(num)) {
            val.kind = ProtoValueKind::Int;
            val.int_val = static_cast<i64>(num);
        } else {
            val.kind = ProtoValueKind::Float;
            val.float_val = num;
        }
        return val;
    }
    if (t == LUA_TSTRING) {
        usize len = 0;
        const char* s = lua_tolstring(l, abs_idx, &len);
        val.kind = ProtoValueKind::String;
        val.str_val.assign(s, len);
        return val;
    }
    if (t == LUA_TTABLE) return ReadLuaTableValue(l, abs_idx, depth);
    return std::unexpected(Str{"unsupported prototype value type: "} + lua_typename(l, t));
}

Expected<StagedRawMap, Str> SnapshotDataRaw(lua_State* l) {
    StagedRawMap out;
    lua_getglobal(l, "data");
    if (!lua_istable(l, -1)) {
        lua_pop(l, 1);
        return std::unexpected(Str{"global 'data' table missing"});
    }
    lua_getfield(l, -1, "raw");
    if (!lua_istable(l, -1)) {
        lua_pop(l, 2);
        return std::unexpected(Str{"global 'data.raw' table missing"});
    }
    const int raw_idx = lua_gettop(l);
    lua_pushnil(l);
    while (lua_next(l, raw_idx) != 0) {
        if (lua_type(l, -2) != LUA_TSTRING || !lua_istable(l, -1)) {
            lua_pop(l, 4);
            return std::unexpected(Str{"data.raw categories must map string -> table"});
        }
        const Str cat = lua_tostring(l, -2);
        const int cat_idx = lua_gettop(l);
        auto& cat_map = out[cat];
        lua_pushnil(l);
        while (lua_next(l, cat_idx) != 0) {
            if (lua_type(l, -2) != LUA_TSTRING || !lua_istable(l, -1)) {
                lua_pop(l, 6);
                return std::unexpected(Str{"data.raw[category] entries must map string id -> table"});
            }
            const Str id = lua_tostring(l, -2);
            auto parsed = ReadLuaValue(l, -1, 0u);
            lua_pop(l, 1);
            if (!parsed || parsed->kind != ProtoValueKind::Table) {
                lua_pop(l, 5);
                return std::unexpected(parsed ? Str{"prototype must be a table"} : std::move(parsed.error()));
            }
            StagedProto proto{};
            proto.category = cat;
            proto.id = id;
            proto.fields = std::move(parsed->table_val);
            cat_map.insert_or_assign(id, std::move(proto));
        }
        lua_pop(l, 1);
    }
    lua_pop(l, 2);
    return out;
}

void UpdateProvenance(StagedRawMap& tracked, StagedRawMap&& next_snap, StrView writer_mod) {
    for (auto& [cat, next_cat] : next_snap) {
        auto& prev_cat = tracked[cat];
        for (auto& [id, next_proto] : next_cat) {
            const auto prev_it = prev_cat.find(id);
            if (prev_it == prev_cat.end()) {
                next_proto.source_mod = Str(writer_mod);
                for (const auto& f : next_proto.fields) {
                    next_proto.field_writers.insert_or_assign(f.key, Str(writer_mod));
                }
            } else {
                const auto& prev_proto = prev_it->second;
                next_proto.source_mod = prev_proto.source_mod;
                next_proto.field_writers = prev_proto.field_writers;
                for (const auto& f : next_proto.fields) {
                    const auto* old_v = prev_proto.FindField(f.key);
                    if (old_v == nullptr || !old_v->Equals(*f.value)) {
                        next_proto.field_writers.insert_or_assign(f.key, Str(writer_mod));
                    }
                }
            }
        }
    }
    tracked = std::move(next_snap);
}

// Install Lua-side data.raw + data:extend / patch / remove / get / count / ids / categories helpers.
constexpr StrView kDataBootstrapLuau = R"luau(
data = { raw = {} }
function data:extend(list)
    if type(list) ~= "table" then
        error("data:extend expects a list table")
    end
    for i = 1, #list do
        local proto = list[i]
        if type(proto) ~= "table" then
            error("prototype entry must be a table")
        end
        local cat = proto.type
        local id = proto.id or proto.name
        if type(cat) ~= "string" or cat == "" or type(id) ~= "string" or id == "" then
            error("prototype requires non-empty string 'type' and 'id' (or 'name')")
        end
        proto.id = id
        local bucket = data.raw[cat]
        if bucket == nil then
            bucket = {}
            data.raw[cat] = bucket
        end
        bucket[id] = proto
    end
end
function data.patch(cat, id, delta)
    local bucket = data.raw[cat]
    if bucket == nil or bucket[id] == nil then return false end
    local target = bucket[id]
    for k, v in pairs(delta) do
        if k == "type" or k == "id" then error("cannot patch prototype identity") end
        target[k] = v
    end
    return true
end
function data.remove(cat, id)
    local bucket = data.raw[cat]
    if bucket == nil or bucket[id] == nil then return false end
    bucket[id] = nil
    return true
end
function data.get(cat, id)
    local bucket = data.raw[cat]
    if bucket == nil then return nil end
    return bucket[id]
end
function data.count(cat)
    if cat ~= nil then
        local bucket = data.raw[cat]
        if bucket == nil then return 0 end
        local n = 0
        for _ in pairs(bucket) do n += 1 end
        return n
    end
    local total = 0
    for _, bucket in pairs(data.raw) do
        for _ in pairs(bucket) do total += 1 end
    end
    return total
end
)luau";

bool MatchesSchemaType(ProtoValueKind expected, ProtoValueKind actual) noexcept {
    if (expected == ProtoValueKind::Nil) return true;
    if (expected == ProtoValueKind::Float && actual == ProtoValueKind::Int) return true;
    return expected == actual;
}

void ValidateFieldReferences(const StagedProto& proto, const FieldSchemaRule& rule, const StagedValue& val,
                             const StagedRawMap& all, std::vector<ValidationIssue>& issues) {
    if (rule.ref_category.empty()) return;
    const auto target_cat = all.find(rule.ref_category);
    auto check_ref = [&](StrView ref_id) {
        if (target_cat == all.end() || !target_cat->second.contains(Str(ref_id))) {
            issues.push_back(
                ValidationIssue{proto.category, proto.id, rule.name,
                                "unresolved reference '" + Str(ref_id) + "' in category '" + rule.ref_category + "'",
                                Str(proto.WriterOf(rule.name))});
        }
    };
    if (val.kind == ProtoValueKind::String) {
        check_ref(val.str_val);
    } else if (val.kind == ProtoValueKind::Array) {
        for (const auto& elem : val.array_val) {
            if (elem.kind == ProtoValueKind::String) check_ref(elem.str_val);
        }
    }
}

void ValidateFieldRule(const StagedProto& proto, const FieldSchemaRule& rule, const StagedRawMap& all,
                       std::vector<ValidationIssue>& issues) {
    const StagedValue* val = proto.FindField(rule.name);
    if (val == nullptr) {
        if (rule.required) {
            issues.push_back(ValidationIssue{proto.category, proto.id, rule.name, "missing required field",
                                             Str(proto.WriterOf(rule.name))});
        }
        return;
    }
    if (!MatchesSchemaType(rule.type, val->kind)) {
        issues.push_back(ValidationIssue{proto.category, proto.id, rule.name, "field type mismatch",
                                         Str(proto.WriterOf(rule.name))});
        return;
    }
    if (val->kind == ProtoValueKind::Int || val->kind == ProtoValueKind::Float) {
        const f64 num = val->kind == ProtoValueKind::Int ? static_cast<f64>(val->int_val) : val->float_val;
        if (rule.min_value && num < *rule.min_value) {
            issues.push_back(ValidationIssue{proto.category, proto.id, rule.name, "value below minimum",
                                             Str(proto.WriterOf(rule.name))});
        }
        if (rule.max_value && num > *rule.max_value) {
            issues.push_back(ValidationIssue{proto.category, proto.id, rule.name, "value above maximum",
                                             Str(proto.WriterOf(rule.name))});
        }
    }
    if (rule.non_empty && val->kind == ProtoValueKind::String && val->str_val.empty()) {
        issues.push_back(ValidationIssue{proto.category, proto.id, rule.name, "string field must not be empty",
                                         Str(proto.WriterOf(rule.name))});
    }
    ValidateFieldReferences(proto, rule, *val, all, issues);
}

void ValidateAllPrototypes(const StagedRawMap& all, const ankerl::unordered_dense::map<Str, PrototypeSchema>& schemas,
                           std::vector<ValidationIssue>& issues) {
    for (const auto& [cat, bucket] : all) {
        const auto sit = schemas.find(cat);
        if (sit == schemas.end()) continue;
        const auto& schema = sit->second;
        for (const auto& [id, proto] : bucket) {
            for (const auto& rule : schema.fields) {
                ValidateFieldRule(proto, rule, all, issues);
            }
            if (!schema.allow_extra_fields) {
                for (const auto& f : proto.fields) {
                    if (f.key == "type" || f.key == "id") continue;
                    const bool known =
                        std::ranges::any_of(schema.fields, [&](const FieldSchemaRule& r) { return r.name == f.key; });
                    if (!known) {
                        issues.push_back(
                            ValidationIssue{cat, id, f.key, "unexpected extra field", Str(proto.WriterOf(f.key))});
                    }
                }
            }
        }
    }
}

StrView ArenaDupString(core::VirtualArena& arena, StrView sv) {
    if (sv.empty()) return {};
    auto* dst = arena.AllocNoZero<char>(sv.size() + 1u);
    std::memcpy(dst, sv.data(), sv.size());
    dst[sv.size()] = '\0';
    return StrView{dst, sv.size()};
}

ProtoValue FreezeValue(core::VirtualArena& arena, const StagedValue& src) {
    switch (src.kind) {
    case ProtoValueKind::Nil:
        return ProtoValue{};
    case ProtoValueKind::Bool:
        return ProtoValue::MakeBool(src.bool_val);
    case ProtoValueKind::Int:
        return ProtoValue::MakeInt(src.int_val);
    case ProtoValueKind::Float:
        return ProtoValue::MakeFloat(src.float_val);
    case ProtoValueKind::String:
        return ProtoValue::MakeString(ArenaDupString(arena, src.str_val));
    case ProtoValueKind::Array: {
        auto arr = arena.AllocSpan<ProtoValue>(src.array_val.size());
        for (usize i = 0; i < src.array_val.size(); ++i) {
            arr[i] = FreezeValue(arena, src.array_val[i]);
        }
        return ProtoValue::MakeArray(Span<const ProtoValue>{arr.data(), arr.size()});
    }
    case ProtoValueKind::Table: {
        auto tbl = arena.AllocSpan<ProtoField>(src.table_val.size());
        for (usize i = 0; i < src.table_val.size(); ++i) {
            tbl[i].key = ArenaDupString(arena, src.table_val[i].key);
            tbl[i].value = FreezeValue(arena, *src.table_val[i].value);
        }
        return ProtoValue::MakeTable(Span<const ProtoField>{tbl.data(), tbl.size()});
    }
    }
    return ProtoValue{};
}

void FreezePrototypeRecord(core::VirtualArena& arena, u16 cat_idx, u32 idx, StrView frozen_cat, const StagedProto& src,
                           FrozenPrototype& dst) {
    dst.handle = PrototypeHandle{cat_idx, idx};
    dst.category = frozen_cat;
    dst.id = ArenaDupString(arena, src.id);
    dst.source_mod = ArenaDupString(arena, src.source_mod);

    auto fields = arena.AllocSpan<ProtoField>(src.fields.size());
    for (usize fi = 0; fi < src.fields.size(); ++fi) {
        fields[fi].key = ArenaDupString(arena, src.fields[fi].key);
        fields[fi].value = FreezeValue(arena, *src.fields[fi].value);
    }
    dst.fields = Span<const ProtoField>{fields.data(), fields.size()};

    std::vector<std::pair<Str, Str>> sorted_prov(src.field_writers.begin(), src.field_writers.end());
    std::ranges::sort(sorted_prov, {}, &std::pair<Str, Str>::first);
    auto prov = arena.AllocSpan<FieldProvenance>(sorted_prov.size());
    for (usize pi = 0; pi < sorted_prov.size(); ++pi) {
        prov[pi].field = ArenaDupString(arena, sorted_prov[pi].first);
        prov[pi].writer_mod = ArenaDupString(arena, sorted_prov[pi].second);
    }
    dst.provenance = Span<const FieldProvenance>{prov.data(), prov.size()};
}

Expected<void, std::vector<ValidationIssue>> RunDataPhases(detail::SandboxVm& vm,
                                                           Span<const MountedPackInfo> ordered_packs,
                                                           usize max_script_bytes, StagedRawMap& tracked) {
    constexpr StrView kPhases[] = {"data", "data-updates", "data-final-fixes"};
    for (const StrView phase : kPhases) {
        for (const auto& pack : ordered_packs) {
            if (!pack.mount) continue;
            auto src = PackPlanner::FindPackScript(*pack.mount, phase, max_script_bytes);
            if (!src) continue;
            const Str chunk = pack.manifest.id + "/" + Str(phase) + ".luau";
            if (auto r = vm.RunChunk(pack.manifest.id, chunk, *src); !r) {
                return std::unexpected(
                    std::vector<ValidationIssue>{{{}, {}, {}, "Stage 1 data error: " + r.error(), pack.manifest.id}});
            }
            auto snap = SnapshotDataRaw(vm.l);
            if (!snap) {
                return std::unexpected(std::vector<ValidationIssue>{{{}, {}, {}, snap.error(), pack.manifest.id}});
            }
            UpdateProvenance(tracked, std::move(*snap), pack.manifest.id);
        }
    }
    return {};
}

} // namespace

ProtoValue ProtoValue::MakeBool(bool v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::Bool;
    out.bool_val = v;
    return out;
}

ProtoValue ProtoValue::MakeInt(i64 v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::Int;
    out.int_val = v;
    return out;
}

ProtoValue ProtoValue::MakeFloat(f64 v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::Float;
    out.float_val = v;
    return out;
}

ProtoValue ProtoValue::MakeString(StrView v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::String;
    out.str_val = v;
    return out;
}

ProtoValue ProtoValue::MakeArray(Span<const ProtoValue> v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::Array;
    out.array_val = v;
    return out;
}

ProtoValue ProtoValue::MakeTable(Span<const ProtoField> v) noexcept {
    ProtoValue out;
    out.kind = ProtoValueKind::Table;
    out.table_val = v;
    return out;
}

const ProtoValue* ProtoValue::FindKey(StrView key) const noexcept {
    if (kind != ProtoValueKind::Table) return nullptr;
    for (const auto& f : table_val) {
        if (f.key == key) return &f.value;
    }
    return nullptr;
}

const ProtoValue* FrozenPrototype::FindField(StrView key) const noexcept {
    for (const auto& f : fields) {
        if (f.key == key) return &f.value;
    }
    return nullptr;
}

Opt<bool> FrozenPrototype::GetBool(StrView key) const noexcept {
    const auto* v = FindField(key);
    return (v != nullptr && v->kind == ProtoValueKind::Bool) ? Opt<bool>{v->bool_val} : std::nullopt;
}

Opt<i64> FrozenPrototype::GetInt(StrView key) const noexcept {
    const auto* v = FindField(key);
    return (v != nullptr && v->kind == ProtoValueKind::Int) ? Opt<i64>{v->int_val} : std::nullopt;
}

Opt<f64> FrozenPrototype::GetFloat(StrView key) const noexcept {
    const auto* v = FindField(key);
    if (v == nullptr) return std::nullopt;
    if (v->kind == ProtoValueKind::Float) return v->float_val;
    if (v->kind == ProtoValueKind::Int) return static_cast<f64>(v->int_val);
    return std::nullopt;
}

Opt<StrView> FrozenPrototype::GetString(StrView key) const noexcept {
    const auto* v = FindField(key);
    return (v != nullptr && v->kind == ProtoValueKind::String) ? Opt<StrView>{v->str_val} : std::nullopt;
}

Opt<Span<const ProtoValue>> FrozenPrototype::GetArray(StrView key) const noexcept {
    const auto* v = FindField(key);
    return (v != nullptr && v->kind == ProtoValueKind::Array) ? Opt<Span<const ProtoValue>>{v->array_val}
                                                              : std::nullopt;
}

Opt<Span<const ProtoField>> FrozenPrototype::GetTable(StrView key) const noexcept {
    const auto* v = FindField(key);
    return (v != nullptr && v->kind == ProtoValueKind::Table) ? Opt<Span<const ProtoField>>{v->table_val}
                                                              : std::nullopt;
}

StrView FrozenPrototype::WriterOf(StrView field) const noexcept {
    for (const auto& p : provenance) {
        if (p.field == field) return p.writer_mod;
    }
    return source_mod;
}

struct PrototypeStore::Impl {
    struct CategorySlice {
        StrView name;
        Span<const FrozenPrototype> protos;
        ankerl::unordered_dense::map<StrView, u32> id_to_index;
    };

    explicit Impl(usize arena_reserve_bytes)
        : arena(std::make_unique<core::VirtualArena>(core::VirtualArenaConfig{
              arena_reserve_bytes, core::kDefaultVirtualCommitGranularity, "PrototypeStore", core::MemTag::General})) {}

    std::unique_ptr<core::VirtualArena> arena;
    std::vector<CategorySlice> categories;
    ankerl::unordered_dense::map<StrView, u16> category_index;
    usize total_count = 0;
};

struct DataStage::Impl {
    ankerl::unordered_dense::map<Str, PrototypeSchema> schemas;
};

PrototypeStore::PrototypeStore(usize arena_reserve_bytes) : m_impl(core::MakeHeapBox<Impl>(arena_reserve_bytes)) {}
PrototypeStore::~PrototypeStore() = default;
PrototypeStore::PrototypeStore(PrototypeStore&&) noexcept = default;
PrototypeStore& PrototypeStore::operator=(PrototypeStore&&) noexcept = default;

const FrozenPrototype* PrototypeStore::Get(PrototypeHandle handle) const noexcept {
    if (!handle.Valid() || !m_impl || handle.category >= m_impl->categories.size()) return nullptr;
    const auto& slice = m_impl->categories[handle.category];
    if (handle.index >= slice.protos.size()) return nullptr;
    return &slice.protos[handle.index];
}

PrototypeHandle PrototypeStore::Find(StrView category, StrView id) const noexcept {
    if (!m_impl) return {};
    const auto cit = m_impl->category_index.find(category);
    if (cit == m_impl->category_index.end()) return {};
    const auto& slice = m_impl->categories[cit->second];
    const auto iit = slice.id_to_index.find(id);
    if (iit == slice.id_to_index.end()) return {};
    return PrototypeHandle{cit->second, iit->second};
}

const FrozenPrototype* PrototypeStore::FindProto(StrView category, StrView id) const noexcept {
    return Get(Find(category, id));
}

u16 PrototypeStore::CategoryCount() const noexcept {
    return m_impl ? static_cast<u16>(m_impl->categories.size()) : u16{0u};
}

StrView PrototypeStore::CategoryName(u16 category_idx) const noexcept {
    return (m_impl && category_idx < m_impl->categories.size()) ? m_impl->categories[category_idx].name : StrView{};
}

Span<const FrozenPrototype> PrototypeStore::CategoryPrototypes(u16 category_idx) const noexcept {
    return (m_impl && category_idx < m_impl->categories.size()) ? m_impl->categories[category_idx].protos
                                                                : Span<const FrozenPrototype>{};
}

usize PrototypeStore::Count(StrView category) const noexcept {
    if (!m_impl) return 0u;
    const auto cit = m_impl->category_index.find(category);
    return cit != m_impl->category_index.end() ? m_impl->categories[cit->second].protos.size() : 0u;
}

usize PrototypeStore::TotalCount() const noexcept {
    return m_impl ? m_impl->total_count : 0u;
}

usize PrototypeStore::ArenaBytesUsed() const noexcept {
    return (m_impl && m_impl->arena) ? m_impl->arena->Used() : 0u;
}

DataStage::DataStage() : m_impl(core::MakeHeapBox<Impl>()) {}
DataStage::~DataStage() = default;
DataStage::DataStage(DataStage&&) noexcept = default;
DataStage& DataStage::operator=(DataStage&&) noexcept = default;

void DataStage::RegisterSchema(PrototypeSchema schema) {
    const Str key = schema.category;
    m_impl->schemas.insert_or_assign(key, std::move(schema));
}

Expected<PrototypeStore, std::vector<ValidationIssue>>
DataStage::Run(Span<const MountedPackInfo> ordered_packs, const FrozenSettings& settings, sim::LuauQuotas quotas) {
    detail::SandboxVm vm(quotas);
    if (vm.l == nullptr) {
        return std::unexpected(std::vector<ValidationIssue>{{{}, {}, {}, "failed to create data Luau VM", {}}});
    }
    for (const auto& pack : ordered_packs) {
        if (pack.mount) vm.mod_mounts.insert_or_assign(pack.manifest.id, pack.mount);
    }

    detail::PushFrozenSettingsTable(vm.l, settings, true);
    lua_setglobal(vm.l, "settings");
    if (auto boot = vm.CompileAndLoad("data_bootstrap.luau", kDataBootstrapLuau); !boot) {
        return std::unexpected(std::vector<ValidationIssue>{{{}, {}, {}, boot.error(), {}}});
    }
    if (vm.PcallWithQuota("bootstrap", 0, 0) != 0) {
        const char* err = lua_tostring(vm.l, -1);
        Str msg = err != nullptr ? Str(err) : Str("data bootstrap error");
        lua_pop(vm.l, 1);
        return std::unexpected(std::vector<ValidationIssue>{{{}, {}, {}, std::move(msg), {}}});
    }

    StagedRawMap tracked;
    if (auto ok = RunDataPhases(vm, ordered_packs, quotas.max_script_bytes, tracked); !ok) {
        return std::unexpected(std::move(ok.error()));
    }

    std::vector<ValidationIssue> issues;
    ValidateAllPrototypes(tracked, m_impl->schemas, issues);
    if (!issues.empty()) return std::unexpected(std::move(issues));

    PrototypeStore store;
    auto& arena = *store.m_impl->arena;
    std::vector<Str> sorted_cats;
    sorted_cats.reserve(tracked.size());
    for (const auto& [cat, _] : tracked) sorted_cats.push_back(cat);
    std::ranges::sort(sorted_cats);

    store.m_impl->categories.reserve(sorted_cats.size());
    for (u16 cat_idx = 0; cat_idx < static_cast<u16>(sorted_cats.size()); ++cat_idx) {
        const Str& cat_name = sorted_cats[cat_idx];
        const auto& bucket = tracked.at(cat_name);
        std::vector<Str> sorted_ids;
        sorted_ids.reserve(bucket.size());
        for (const auto& [id, _] : bucket) sorted_ids.push_back(id);
        std::ranges::sort(sorted_ids);

        const StrView frozen_cat = ArenaDupString(arena, cat_name);
        auto protos = arena.AllocSpan<FrozenPrototype>(sorted_ids.size());
        PrototypeStore::Impl::CategorySlice slice{};
        slice.name = frozen_cat;
        slice.id_to_index.reserve(sorted_ids.size());
        for (u32 idx = 0; idx < static_cast<u32>(sorted_ids.size()); ++idx) {
            FreezePrototypeRecord(arena, cat_idx, idx, frozen_cat, bucket.at(sorted_ids[idx]), protos[idx]);
            slice.id_to_index.insert_or_assign(protos[idx].id, idx);
        }
        slice.protos = Span<const FrozenPrototype>{protos.data(), protos.size()};
        store.m_impl->category_index.insert_or_assign(frozen_cat, cat_idx);
        store.m_impl->total_count += sorted_ids.size();
        store.m_impl->categories.push_back(std::move(slice));
    }
    return store;
}

} // namespace modding
