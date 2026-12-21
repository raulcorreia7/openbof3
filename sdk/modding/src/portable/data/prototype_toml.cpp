#include <openbof3/modding/prototype_registry.hpp>

#include <cmath>
#include <toml++/toml.hpp>

namespace openbof3::sdk::modding {
namespace {

[[nodiscard]] Expected<PrototypeValue, Str> toml_node_to_value(const toml::node& node) {
    if (const auto* v = node.as_integer()) {
        return PrototypeValue{static_cast<i64>(v->get())};
    }
    if (const auto* v = node.as_floating_point()) {
        const f64 num = v->get();
        if (!std::isfinite(num)) {
            return std::unexpected(Str{"non-finite floating point value"});
        }
        return PrototypeValue{num};
    }
    if (const auto* v = node.as_boolean()) {
        return PrototypeValue{v->get()};
    }
    if (const auto* v = node.as_string()) {
        return PrototypeValue{Str(v->get())};
    }
    if (const auto* arr = node.as_array()) {
        std::vector<Str> items;
        items.reserve(arr->size());
        for (const toml::node& elem : *arr) {
            if (const auto* s = elem.as_string()) {
                items.emplace_back(s->get());
            } else {
                return std::unexpected(Str{"array fields must contain only strings"});
            }
        }
        return PrototypeValue{std::move(items)};
    }
    return std::unexpected(Str{"unsupported TOML field type"});
}

struct PrototypeDocument {
    StrView mod;
    PrototypeBatch batch;
    std::vector<ValidationIssue> issues;

    void error(StrView category, StrView id, StrView field, Str message) {
        issues.push_back({ValidationSeverity::Error, Str(category), Str(id), Str(field), std::move(message)});
    }

    PrototypeFieldMap fields(const toml::table& table, StrView category, StrView id, bool metadata = false) {
        PrototypeFieldMap result;
        for (const auto& [key, node] : table) {
            const auto name = key.str();
            if (name == "id" || (metadata && (name == "category" || name == "type"))) continue;
            auto value = toml_node_to_value(node);
            if (value)
                result.emplace(Str(name), std::move(*value));
            else
                error(category, id, name, std::move(value.error()));
        }
        return result;
    }

    void array_override(const toml::node& node) {
        const auto* table = node.as_table();
        if (!table) {
            error("override", {}, {}, "[[override]] entries must be tables");
            return;
        }
        auto category = (*table)["category"].value<StrView>();
        if (!category) category = (*table)["type"].value<StrView>();
        const auto id = (*table)["id"].value<StrView>();
        if (!category || category->empty() || !id || id->empty()) {
            error("override", {}, {}, "[[override]] entry requires non-empty 'category' and 'id'");
            return;
        }
        batch.patches.push_back({Str(*category), Str(*id), Str(mod), fields(*table, *category, *id, true)});
    }

    void table_override(StrView category, const toml::node& node) {
        const auto* table = node.as_table();
        if (!table) {
            error(category, {}, {}, "[override.<category>] must be a table");
            return;
        }
        for (const auto& [key, value] : *table) {
            const auto id = key.str();
            const auto* delta = value.as_table();
            if (!delta) {
                error(category, id, {}, "[override.<category>.<id>] must be a table");
                continue;
            }
            batch.patches.push_back({Str(category), Str(id), Str(mod), fields(*delta, category, id)});
        }
    }

    void overrides(const toml::node& node) {
        if (const auto* array = node.as_array()) {
            for (const auto& entry : *array) array_override(entry);
        } else if (const auto* table = node.as_table()) {
            for (const auto& [key, entry] : *table) table_override(key.str(), entry);
        } else
            error("override", {}, {}, "'override' must be a table or array of tables");
    }

    void definition(StrView category, const toml::node& entry) {
        const auto* table = entry.as_table();
        if (!table) {
            error(category, {}, {}, "[[" + Str(category) + "]] entries must be tables");
            return;
        }
        const auto id = (*table)["id"].value<StrView>();
        if (!id || id->empty()) {
            error(category, {}, "id", "prototype entry missing non-empty 'id'");
            return;
        }
        Prototype row;
        row.category = category;
        row.id = *id;
        row.source_mod = mod;
        row.fields = fields(*table, category, *id);
        batch.definitions.push_back(std::move(row));
    }

    void read(const toml::table& root) {
        for (const auto& [key, node] : root) {
            const auto category = key.str();
            if (category == "override") {
                overrides(node);
            } else if (const auto* rows = node.as_array()) {
                for (const auto& entry : *rows) definition(category, entry);
            } else
                error(category, {}, {},
                      "top-level prototype section must be an array of tables ([[" + Str(category) + "]])");
        }
    }
};

} // namespace

Expected<usize, std::vector<ValidationIssue>> PrototypeRegistry::load_toml(StrView text, StrView mod) {
    if (is_frozen())
        return std::unexpected(std::vector<ValidationIssue>{
            {ValidationSeverity::Error, {}, {}, {}, "cannot load TOML: registry is frozen"}});
    PrototypeDocument document{mod, {}, {}};
    try {
        document.read(toml::parse(text));
    } catch (const toml::parse_error& err) {
        document.error({}, {}, {}, "TOML parse error: " + Str(err.description()));
    }
    if (!document.issues.empty()) return std::unexpected(std::move(document.issues));
    return apply(std::move(document.batch));
}

} // namespace openbof3::sdk::modding
