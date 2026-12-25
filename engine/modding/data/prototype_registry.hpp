#pragma once

// Dynamic, unlimited, schema-validated PrototypeRegistry for OpenBOF modding.
// Zero fixed-array ceilings: supports core RPG domains (item, skill, enemy, formation,
// area, quest, recipe) plus arbitrary mod-defined custom categories with full load/override
// and cross-reference validation.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <openbof/modding/string_map.hpp>
#include <openbof/modding/validation.hpp>

#include <compare>
#include <functional>
#include <variant>
#include <vector>

namespace openbof::modding {

using core::Expected;
using core::f64;
using core::i64;
using core::Opt;
using core::Str;
using core::StringMap;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

enum class PrototypeCategory : u8 {
    Item = 0,
    Skill,
    Enemy,
    Formation,
    Area,
    Quest,
    Recipe,
    Custom,
};

[[nodiscard]] StrView CategoryName(PrototypeCategory category) noexcept;
[[nodiscard]] PrototypeCategory ParseCategory(StrView name) noexcept;

using PrototypeValue = std::variant<i64, f64, bool, Str, std::vector<Str>>;
using PrototypeFieldMap = StringMap<PrototypeValue>;

enum class PrototypeFieldType : u8 {
    Any = 0,
    Int,
    Number,
    Bool,
    String,
    StringList,
};

struct FieldRule {
    Str name;
    PrototypeFieldType type = PrototypeFieldType::Any;
    bool required = false;
    Opt<f64> min_value;
    Opt<f64> max_value;
    bool non_empty = false;
    Str ref_category;
};

struct PrototypeSchema {
    Str category;
    std::vector<FieldRule> fields;
    bool allow_extra_fields = true;
};

struct PrototypeHandle {
    static constexpr u32 kInvalidIndex = ~u32{0};
    u32 index = kInvalidIndex;

    [[nodiscard]] constexpr bool Valid() const noexcept { return index != kInvalidIndex; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
    auto operator<=>(const PrototypeHandle&) const = default;
};

struct Prototype {
    Str category;
    Str id;
    Str source_mod;
    std::vector<Str> override_history;
    PrototypeFieldMap fields;
    u32 revision = 0;

    Prototype& Set(Str key, PrototypeValue value);

    [[nodiscard]] bool HasField(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> GetInt(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> GetNumber(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> GetBool(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> GetString(StrView key) const noexcept;
    [[nodiscard]] const std::vector<Str>* GetStringList(StrView key) const noexcept;
};

struct PrototypeBatch {
    struct Patch {
        Str category;
        Str id;
        Str source_mod;
        PrototypeFieldMap fields;
    };

    std::vector<Prototype> definitions;
    std::vector<Patch> patches;
};

class PrototypeRegistry {
public:
    using ValidatorFn = std::function<void(const Prototype&, std::vector<ValidationIssue>&)>;

    PrototypeRegistry();

    void RegisterSchema(PrototypeSchema schema);
    void RegisterValidator(Str category, ValidatorFn validator);

    [[nodiscard]] Expected<PrototypeHandle, std::vector<ValidationIssue>> RegisterPrototype(Prototype proto);
    [[nodiscard]] Expected<PrototypeHandle, std::vector<ValidationIssue>> UpsertPrototype(Prototype proto);
    [[nodiscard]] Expected<void, std::vector<ValidationIssue>>
    PatchPrototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id = "override");
    [[nodiscard]] Expected<bool, ValidationIssue> RemovePrototype(StrView category, StrView id);

    // Parses TOML tables (`[[item]]`, `[[skill]]`, `[[enemy]]`, `[[formation]]`, `[[area]]`,
    // `[[quest]]`, `[[recipe]]`, custom `[[<category>]]`, `[[override]]`, `[override.<cat>.<id>]`).
    // Returns number of prototypes registered or patched. Atomic: rejects invalid batches cleanly.
    [[nodiscard]] Expected<usize, std::vector<ValidationIssue>> LoadToml(StrView toml_text, StrView mod_id = "data");

    // Validates cross-category references (e.g. formation->enemy, recipe->item, area->formation).
    [[nodiscard]] std::vector<ValidationIssue> ValidateReferences() const;

    // Validates all cross-references and locks the registry against further Stage 2 mutations.
    [[nodiscard]] Expected<void, std::vector<ValidationIssue>> Freeze();
    void Unfreeze() noexcept { m_frozen = false; }
    [[nodiscard]] bool IsFrozen() const noexcept { return m_frozen; }

    [[nodiscard]] const Prototype* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] const Prototype* find(PrototypeCategory category, StrView id) const noexcept;
    [[nodiscard]] const Prototype* get(PrototypeHandle handle) const noexcept;
    [[nodiscard]] PrototypeHandle HandleOf(StrView category, StrView id) const noexcept;

    [[nodiscard]] usize Count(StrView category) const noexcept;
    [[nodiscard]] usize Count(PrototypeCategory category) const noexcept;
    [[nodiscard]] usize TotalCount() const noexcept;
    [[nodiscard]] std::vector<Str> Categories() const;
    [[nodiscard]] std::vector<Str> Ids(StrView category) const;
    [[nodiscard]] std::vector<Str> Ids(PrototypeCategory category) const;

    [[nodiscard]] const PrototypeSchema* FindSchema(StrView category) const noexcept;

    template <class Fn> void ForEach(Fn&& visit) const {
        for (const auto& slot : m_slots) {
            if (slot.alive) visit(slot.proto);
        }
    }

    // Validate definitions and ordered patches once before publishing any changes.
    [[nodiscard]] Expected<usize, std::vector<ValidationIssue>> Apply(PrototypeBatch batch);

    void clear();

private:
    void PrepareReplacement(Prototype& next) const;
    PrototypeHandle Publish(Prototype next);

    struct Slot {
        Prototype proto;
        bool alive = false;
    };

    void RegisterBuiltinSchemas();
    [[nodiscard]] std::vector<ValidationIssue> ValidateSingle(const Prototype& proto) const;
    [[nodiscard]] PrototypeHandle AllocateSlot(Prototype proto);

    bool m_frozen = false;
    std::vector<Slot> m_slots;
    StringMap<StringMap<u32>> m_index;
    StringMap<PrototypeSchema> m_schemas;
    StringMap<std::vector<ValidatorFn>> m_validators;
};

} // namespace openbof::modding
