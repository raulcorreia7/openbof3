#pragma once

// Stage 1.1-1.3 Nested data.raw[category][id] VM and VirtualArena-backed PrototypeStore
// with O(1) PrototypeHandle{u16 category, u32 index}, per-field provenance, and schema validation.

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>

#include <compare>
#include <modding/pack_planner.hpp>
#include <modding/settings_stage.hpp>
#include <vector>

namespace modding {

using core::Expected;
using core::f64;
using core::i64;
using core::kBytesPerMiB;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u16;
using core::u32;
using core::u8;
using core::usize;

struct PrototypeHandle {
    static constexpr u16 kInvalidCategory = 0xFFFFu;
    static constexpr u32 kInvalidIndex = 0xFFFFFFFFu;

    u16 category = kInvalidCategory;
    u32 index = kInvalidIndex;

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return category != kInvalidCategory && index != kInvalidIndex;
    }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr auto operator<=>(const PrototypeHandle&) const noexcept = default;
};

enum class ProtoValueKind : u8 {
    Nil = 0,
    Bool,
    Int,
    Float,
    String,
    Array,
    Table,
};

struct ProtoField;

struct ProtoValue {
    ProtoValueKind kind = ProtoValueKind::Nil;
    union {
        bool bool_val;
        i64 int_val;
        f64 float_val;
        StrView str_val;
        Span<const ProtoValue> array_val;
        Span<const ProtoField> table_val;
    };

    ProtoValue() noexcept : kind(ProtoValueKind::Nil), int_val(0) {}
    [[nodiscard]] static ProtoValue MakeBool(bool v) noexcept;
    [[nodiscard]] static ProtoValue MakeInt(i64 v) noexcept;
    [[nodiscard]] static ProtoValue MakeFloat(f64 v) noexcept;
    [[nodiscard]] static ProtoValue MakeString(StrView v) noexcept;
    [[nodiscard]] static ProtoValue MakeArray(Span<const ProtoValue> v) noexcept;
    [[nodiscard]] static ProtoValue MakeTable(Span<const ProtoField> v) noexcept;

    [[nodiscard]] const ProtoValue* FindKey(StrView key) const noexcept;
};

struct ProtoField {
    StrView key;
    ProtoValue value;
};

struct FieldProvenance {
    StrView field;
    StrView writer_mod;
};

struct FrozenPrototype {
    PrototypeHandle handle{};
    StrView category;
    StrView id;
    StrView source_mod;
    Span<const ProtoField> fields;
    Span<const FieldProvenance> provenance;

    [[nodiscard]] const ProtoValue* FindField(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> GetBool(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> GetInt(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> GetFloat(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> GetString(StrView key) const noexcept;
    [[nodiscard]] Opt<Span<const ProtoValue>> GetArray(StrView key) const noexcept;
    [[nodiscard]] Opt<Span<const ProtoField>> GetTable(StrView key) const noexcept;
    [[nodiscard]] StrView WriterOf(StrView field) const noexcept;
};

struct FieldSchemaRule {
    Str name;
    ProtoValueKind type = ProtoValueKind::Nil; // Nil means any type accepted
    bool required = false;
    Opt<f64> min_value;
    Opt<f64> max_value;
    bool non_empty = false;
    Str ref_category;
};

struct PrototypeSchema {
    Str category;
    std::vector<FieldSchemaRule> fields;
    bool allow_extra_fields = true;
};

struct ValidationIssue {
    Str category;
    Str id;
    Str field;
    Str message;
    Str culprit_mod;
};

// Contiguous VirtualArena-backed frozen prototype store with O(1) handle lookup.
class PrototypeStore {
public:
    static constexpr usize kDefaultArenaReserveBytes = usize{64} * kBytesPerMiB;

    explicit PrototypeStore(usize arena_reserve_bytes = kDefaultArenaReserveBytes);
    ~PrototypeStore();

    PrototypeStore(const PrototypeStore&) = delete;
    PrototypeStore& operator=(const PrototypeStore&) = delete;
    PrototypeStore(PrototypeStore&&) noexcept;
    PrototypeStore& operator=(PrototypeStore&&) noexcept;

    [[nodiscard]] const FrozenPrototype* Get(PrototypeHandle handle) const noexcept;
    [[nodiscard]] PrototypeHandle Find(StrView category, StrView id) const noexcept;
    [[nodiscard]] const FrozenPrototype* FindProto(StrView category, StrView id) const noexcept;

    [[nodiscard]] u16 CategoryCount() const noexcept;
    [[nodiscard]] StrView CategoryName(u16 category_idx) const noexcept;
    [[nodiscard]] Span<const FrozenPrototype> CategoryPrototypes(u16 category_idx) const noexcept;
    [[nodiscard]] usize Count(StrView category) const noexcept;
    [[nodiscard]] usize TotalCount() const noexcept;
    [[nodiscard]] usize ArenaBytesUsed() const noexcept;

private:
    friend class DataStage;

    struct Impl;
    core::HeapBox<Impl> m_impl;
};

class DataStage {
public:
    DataStage();
    ~DataStage();
    DataStage(const DataStage&) = delete;
    DataStage& operator=(const DataStage&) = delete;
    DataStage(DataStage&&) noexcept;
    DataStage& operator=(DataStage&&) noexcept;

    void RegisterSchema(PrototypeSchema schema);

    // Runs data.luau -> data-updates.luau -> data-final-fixes.luau in pack order against a nested
    // data.raw[category][id] Luau 0.750 O2 VM with frozen settings.startup and VFS require(), validates schemas
    // and cross-category references, and freezes into a contiguous VirtualArena-backed PrototypeStore.
    [[nodiscard]] Expected<PrototypeStore, std::vector<ValidationIssue>>
    Run(Span<const MountedPackInfo> ordered_packs, const FrozenSettings& settings = {}, sim::LuauQuotas quotas = {});

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

} // namespace modding
