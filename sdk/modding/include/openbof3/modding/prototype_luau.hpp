#pragma once

// PrototypeDb interoperability for the validated PrototypeRegistry.
// Kept in the engine-linked mod runtime so the data registry stays portable.

#include <openbof3/modding/prototype_registry.hpp>

namespace engine::sim {
class PrototypeDb;
}

namespace openbof3::sdk::modding {

// Bridges Factorio Stage 1 Luau PrototypeDb records into this validated registry.
// A synchronized import applies removals and preserves unchanged TOML values and provenance.
[[nodiscard]] Expected<usize, std::vector<ValidationIssue>> import_from_luau_db(PrototypeRegistry& registry,
                                                                                const engine::sim::PrototypeDb& db,
                                                                                StrView default_mod_id = "luau",
                                                                                bool synchronize = false);

void export_to_luau_db(const PrototypeRegistry& registry, engine::sim::PrototypeDb& db);

} // namespace openbof3::sdk::modding
