#pragma once

// Typed Breath of Fire III party catalog imported from Stage 1 prototypes.
// Values keep the BOF3 domain units without the retail disc byte ceilings.

#include <bof3/types.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/prototype_registry.hpp>
#include <openbof3/modding/validation.hpp>

#include <expected>
#include <optional>
#include <vector>

namespace bof3 {

using engine::core::Str;
using engine::core::StrView;

struct MasterMilestone {
    i64 level{};
    i64 skill{};
};

struct Master {
    Str id;
    Str name;
    Str description;
    std::optional<i64> index;
    i64 hp_mod{};
    i64 ap_mod{};
    i64 pwr_mod{};
    i64 def_mod{};
    i64 agl_mod{};
    i64 intel_mod{};
    std::vector<MasterMilestone> milestones;

    [[nodiscard]] StrView display_name() const noexcept { return name.empty() ? StrView{id} : StrView{name}; }
};

struct GeneResistance {
    i64 element{};
    i64 rank{};
};

struct DragonGene {
    Str id;
    Str name;
    Str description;
    std::optional<i64> index;
    bool base{};
    i64 ap_cost{};
    f64 hp_mult{1.0};
    f64 pwr_mult{1.0};
    f64 def_mult{1.0};
    f64 agl_mult{1.0};
    f64 intel_mult{1.0};
    std::vector<i64> skills;
    std::vector<GeneResistance> resistances;

    [[nodiscard]] StrView display_name() const noexcept { return name.empty() ? StrView{id} : StrView{name}; }
};

struct PartyMemberPrototype {
    Str id;
    std::optional<Str> master;
    std::optional<i64> level;
    i64 exp{};
};

struct CampaignCatalog {
    std::vector<Master> masters;
    std::vector<DragonGene> dragon_genes;
    std::vector<PartyMemberPrototype> party_members;

    [[nodiscard]] const Master* find_master(StrView id) const noexcept;
    [[nodiscard]] const DragonGene* find_dragon_gene(StrView id) const noexcept;
    [[nodiscard]] const PartyMemberPrototype* find_party_member(StrView id) const noexcept;
    [[nodiscard]] bool empty() const noexcept;
};

using CampaignCatalogIssues = std::vector<openbof3::sdk::modding::ValidationIssue>;

// Registers base field types before Stage 1 runs. Suffix-indexed milestone,
// skill and resistance fields stay open for unlimited rows.
void register_campaign_catalog_schemas(openbof3::sdk::modding::PrototypeRegistry& prototypes);

// Copies existing master, dragon_gene and party_member rows (retail content
// catalog) into a Stage 1 registry so data.patch can amend them.
[[nodiscard]] std::expected<void, CampaignCatalogIssues>
seed_campaign_catalog(const engine::sim::PrototypeDb& existing, openbof3::sdk::modding::PrototypeRegistry& prototypes);

// Publishes Stage 1 campaign rows into an existing content catalog, keeping
// unrelated categories and unmodified retail rows intact. Returns rows merged.
usize merge_campaign_catalog(const openbof3::sdk::modding::PrototypeRegistry& prototypes,
                             engine::sim::PrototypeDb& catalog);

// Extracts typed BOF3 content from a prototype source. Any malformed record
// rejects the whole import.
[[nodiscard]] std::expected<CampaignCatalog, CampaignCatalogIssues>
import_campaign_catalog(const engine::sim::PrototypeDb& catalog);

[[nodiscard]] std::expected<CampaignCatalog, CampaignCatalogIssues>
import_campaign_catalog(const openbof3::sdk::modding::PrototypeRegistry& prototypes);

} // namespace bof3
