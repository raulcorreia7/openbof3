#pragma once

// Dynamic, unlimited, schema-validated PrototypeRegistry for OpenBOF3 modding.
// Zero fixed-array ceilings: supports core RPG domains (item, skill, enemy, formation,
// area, quest, recipe) plus arbitrary mod-defined custom categories with full load/override
// and cross-reference validation.

#include <openbof3/sdk/types.hpp>

#include <ankerl/unordered_dense.h>
#include <compare>
#include <functional>
#include <variant>
#include <vector>

namespace engine::sim {
class PrototypeDb;
}

namespace openbof3::sdk::modding {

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

[[nodiscard]] StrView category_name(PrototypeCategory category) noexcept;
[[nodiscard]] PrototypeCategory parse_category(StrView name) noexcept;

using PrototypeValue = std::variant<i64, f64, bool, Str, std::vector<Str>>;
using PrototypeFieldMap = ankerl::unordered_dense::map<Str, PrototypeValue>;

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

enum class ValidationSeverity : u8 {
    Error = 0,
    Warning,
};

struct ValidationIssue {
    ValidationSeverity severity = ValidationSeverity::Error;
    Str category;
    Str id;
    Str field;
    Str message;
};

struct PrototypeHandle {
    static constexpr u32 kInvalidIndex = ~u32{0};
    u32 index = kInvalidIndex;

    [[nodiscard]] constexpr bool valid() const noexcept { return index != kInvalidIndex; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }
    auto operator<=>(const PrototypeHandle&) const = default;
};

struct Prototype {
    Str category;
    Str id;
    Str source_mod;
    std::vector<Str> override_history;
    PrototypeFieldMap fields;
    u32 revision = 0;

    Prototype& set(Str key, PrototypeValue value);

    [[nodiscard]] bool has_field(StrView key) const noexcept;
    [[nodiscard]] Opt<i64> get_int(StrView key) const noexcept;
    [[nodiscard]] Opt<f64> get_number(StrView key) const noexcept;
    [[nodiscard]] Opt<bool> get_bool(StrView key) const noexcept;
    [[nodiscard]] Opt<StrView> get_string(StrView key) const noexcept;
    [[nodiscard]] const std::vector<Str>* get_string_list(StrView key) const noexcept;
};

class PrototypeRegistry {
public:
    using ValidatorFn = std::function<void(const Prototype&, std::vector<ValidationIssue>&)>;

    PrototypeRegistry();

    void register_schema(PrototypeSchema schema);
    void register_validator(Str category, ValidatorFn validator);

    [[nodiscard]] Expected<PrototypeHandle, std::vector<ValidationIssue>> register_prototype(Prototype proto);
    [[nodiscard]] Expected<PrototypeHandle, std::vector<ValidationIssue>> upsert_prototype(Prototype proto);
    [[nodiscard]] Expected<void, std::vector<ValidationIssue>>
    patch_prototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id = "override");
    [[nodiscard]] Expected<bool, ValidationIssue> remove_prototype(StrView category, StrView id);

    // Parses TOML tables (`[[item]]`, `[[skill]]`, `[[enemy]]`, `[[formation]]`, `[[area]]`,
    // `[[quest]]`, `[[recipe]]`, custom `[[<category>]]`, `[[override]]`, `[override.<cat>.<id>]`).
    // Returns number of prototypes registered or patched. Atomic: rejects invalid batches cleanly.
    [[nodiscard]] Expected<usize, std::vector<ValidationIssue>> load_toml(StrView toml_text, StrView mod_id = "data");

    // Bridges Factorio Stage 1 Luau PrototypeDb records into this validated registry.
    // A synchronized import applies removals and preserves unchanged TOML values and provenance.
    [[nodiscard]] Expected<usize, std::vector<ValidationIssue>>
    import_from_luau_db(const engine::sim::PrototypeDb& db, StrView default_mod_id = "luau", bool synchronize = false);
    void export_to_luau_db(engine::sim::PrototypeDb& db) const;

    // Validates cross-category references (e.g. formation->enemy, recipe->item, area->formation).
    [[nodiscard]] std::vector<ValidationIssue> validate_references() const;

    // Validates all cross-references and locks the registry against further Stage 2 mutations.
    [[nodiscard]] Expected<void, std::vector<ValidationIssue>> freeze();
    void unfreeze() noexcept { frozen_ = false; }
    [[nodiscard]] bool is_frozen() const noexcept { return frozen_; }

    [[nodiscard]] const Prototype* find(StrView category, StrView id) const noexcept;
    [[nodiscard]] const Prototype* find(PrototypeCategory category, StrView id) const noexcept;
    [[nodiscard]] const Prototype* get(PrototypeHandle handle) const noexcept;
    [[nodiscard]] PrototypeHandle handle_of(StrView category, StrView id) const noexcept;

    [[nodiscard]] usize count(StrView category) const noexcept;
    [[nodiscard]] usize count(PrototypeCategory category) const noexcept;
    [[nodiscard]] usize total_count() const noexcept;
    [[nodiscard]] std::vector<Str> categories() const;
    [[nodiscard]] std::vector<Str> ids(StrView category) const;
    [[nodiscard]] std::vector<Str> ids(PrototypeCategory category) const;

    void clear();

private:
    struct Slot {
        Prototype proto;
        bool alive = false;
    };

    void register_builtin_schemas();
    [[nodiscard]] std::vector<ValidationIssue> validate_single(const Prototype& proto) const;
    [[nodiscard]] PrototypeHandle allocate_slot(Prototype proto);

    bool frozen_ = false;
    std::vector<Slot> slots_;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, u32>> index_;
    ankerl::unordered_dense::map<Str, PrototypeSchema> schemas_;
    ankerl::unordered_dense::map<Str, std::vector<ValidatorFn>> validators_;
};

} // namespace openbof3::sdk::modding
