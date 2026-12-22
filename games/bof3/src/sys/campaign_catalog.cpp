#include <openbof/modding/prototype_luau.hpp>

#include "campaign_catalog_fields.hpp"

namespace bof3 {
namespace {

using namespace catalog_detail;
using openbof::modding::Prototype;
using openbof::modding::PrototypeBatch;
using openbof::modding::PrototypeFieldType;
using openbof::modding::PrototypeRegistry;

template <typename T> const T* FindById(const std::vector<T>& entries, StrView id) noexcept {
    const auto it = std::ranges::find_if(entries, [id](const T& entry) { return StrView{entry.id} == id; });
    return it == entries.end() ? nullptr : &*it;
}

Prototype ToPrototype(const PrototypeRecord& record) {
    Prototype proto;
    proto.category = record.category;
    proto.id = record.id;
    proto.source_mod = record.writers.empty() ? Str{"retail"} : record.writers.back();
    for (const auto& [key, value] : record.numbers) {
        i64 whole{};
        if (ToI64(value, whole))
            proto.Set(key, whole);
        else
            proto.Set(key, value);
    }
    for (const auto& [key, value] : record.strings) proto.Set(key, value);
    for (const auto& [key, value] : record.flags) proto.Set(key, value);
    return proto;
}

} // namespace

const Master* CampaignCatalog::FindMaster(StrView id) const noexcept {
    return FindById(masters, id);
}

const DragonGene* CampaignCatalog::FindDragonGene(StrView id) const noexcept {
    return FindById(dragon_genes, id);
}

const PartyMemberPrototype* CampaignCatalog::FindPartyMember(StrView id) const noexcept {
    return FindById(party_members, id);
}

bool CampaignCatalog::empty() const noexcept {
    return masters.empty() && dragon_genes.empty() && party_members.empty();
}

void RegisterCampaignCatalogSchemas(PrototypeRegistry& prototypes) {
    prototypes.RegisterSchema({"master",
                               {
                                   {"name", PrototypeFieldType::String, false, {}, {}, true, {}},
                                   {"description", PrototypeFieldType::String, false, {}, {}, false, {}},
                                   {"index", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                   {"hp_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                   {"ap_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                   {"pwr_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                   {"def_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                   {"agl_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                                   {"intel_mod", PrototypeFieldType::Int, false, {}, {}, false, {}},
                               },
                               true});
    prototypes.RegisterSchema({"dragon_gene",
                               {
                                   {"name", PrototypeFieldType::String, false, {}, {}, true, {}},
                                   {"description", PrototypeFieldType::String, false, {}, {}, false, {}},
                                   {"index", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                   {"base", PrototypeFieldType::Bool, false, {}, {}, false, {}},
                                   {"ap_cost", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                   {"hp_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                   {"pwr_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                   {"def_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                   {"agl_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                                   {"intel_mult", PrototypeFieldType::Number, false, 0.0, {}, false, {}},
                               },
                               true});
    prototypes.RegisterSchema({"party_member",
                               {
                                   {"master", PrototypeFieldType::String, false, {}, {}, true, {}},
                                   {"level", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                                   {"exp", PrototypeFieldType::Int, false, 0.0, {}, false, {}},
                               },
                               false});
}

std::expected<void, CampaignCatalogIssues> SeedCampaignCatalog(const sim::PrototypeDb& existing,
                                                               PrototypeRegistry& prototypes) {
    PrototypeBatch batch;
    for (const StrView category : kCampaignCategories) {
        for (const Str& id : existing.Ids(category)) {
            const auto* record = existing.find(category, id);
            if (!record) continue;
            batch.definitions.push_back(ToPrototype(*record));
        }
    }
    auto applied = prototypes.Apply(std::move(batch));
    if (!applied) return std::unexpected(std::move(applied.error()));
    return {};
}

usize MergeCampaignCatalog(const PrototypeRegistry& prototypes, sim::PrototypeDb& catalog) {
    sim::PrototypeDb staged;
    openbof::modding::ExportToLuauDb(prototypes, staged);
    usize merged{};
    for (const StrView category : kCampaignCategories) {
        for (const Str& id : staged.Ids(category)) {
            const auto* record = staged.find(category, id);
            if (!record) continue;
            Str writer;
            if (const auto* proto = prototypes.find(category, id); proto && !proto->source_mod.empty())
                writer = proto->source_mod;
            catalog.Upsert(*record, writer);
            ++merged;
        }
    }
    return merged;
}

std::expected<CampaignCatalog, CampaignCatalogIssues> ImportCampaignCatalog(const sim::PrototypeDb& catalog) {
    CampaignCatalog result;
    std::vector<ValidationIssue> issues;
    for (const Str& id : catalog.Ids(kMasterCategory)) {
        if (const auto* record = catalog.find(kMasterCategory, id))
            result.masters.push_back(ReadMaster(*record, issues));
    }
    for (const Str& id : catalog.Ids(kDragonGeneCategory)) {
        if (const auto* record = catalog.find(kDragonGeneCategory, id))
            result.dragon_genes.push_back(ReadDragonGene(*record, issues));
    }
    for (const Str& id : catalog.Ids(kPartyMemberCategory)) {
        if (const auto* record = catalog.find(kPartyMemberCategory, id))
            result.party_members.push_back(ReadPartyMember(*record, issues));
    }
    if (!issues.empty()) return std::unexpected(std::move(issues));
    return result;
}

std::expected<CampaignCatalog, CampaignCatalogIssues> ImportCampaignCatalog(const PrototypeRegistry& prototypes) {
    sim::PrototypeDb staged;
    openbof::modding::ExportToLuauDb(prototypes, staged);
    return ImportCampaignCatalog(staged);
}

} // namespace bof3
