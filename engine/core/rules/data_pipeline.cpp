#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>

#include <algorithm>
#include <utility>

namespace core::rules {
namespace {

void SetError(Str* out_error, StrView msg) {
    if (out_error != nullptr) {
        *out_error = Str{msg};
    }
}

} // namespace

bool DataPipeline::AdvanceStage(DataStage next) noexcept {
    if (next == DataStage::Frozen || m_stage == DataStage::Frozen) return false;
    if (static_cast<u8>(next) <= static_cast<u8>(m_stage)) return false;
    m_stage = next;
    return true;
}

Expected<void, Str> DataPipeline::Extend(StrView category, StrView id, json::Value data) {
    if (m_stage != DataStage::Register && m_stage != DataStage::FinalFixes) {
        return std::unexpected(Str{"Extend is only allowed in Register or FinalFixes stage"});
    }
    if (category.empty() || id.empty()) {
        return std::unexpected(Str{"prototype category and id must be non-empty"});
    }
    CategoryBucket& bucket = m_categories[Str{category}];
    const StrID key{id};
    if (const auto it = bucket.by_id.find(key); it != bucket.by_id.end()) {
        bucket.records[it->second].data = std::move(data);
        return {};
    }
    const usize idx = bucket.records.size();
    bucket.records.push_back(PrototypeRecord{
        .category = Str{category},
        .id = Str{id},
        .str_id = key,
        .runtime_id = static_cast<u32>(idx),
        .data = std::move(data),
    });
    bucket.by_id.emplace(key, idx);
    return {};
}

PatchResult DataPipeline::Patch(StrView category, StrView id, const PatchOperation& op, const StringSet& loaded_mods,
                                Str* out_error) {
    if (m_stage != DataStage::Patch && m_stage != DataStage::FinalFixes) {
        SetError(out_error, "Patch is only allowed in Patch or FinalFixes stage");
        return PatchResult::Failed;
    }
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) {
        SetError(out_error, "prototype category not found");
        return PatchResult::Failed;
    }
    CategoryBucket& bucket = cat_it->second;
    const auto rec_it = bucket.by_id.find(StrID{id});
    if (rec_it == bucket.by_id.end()) {
        SetError(out_error, "prototype id not found");
        return PatchResult::Failed;
    }
    return ApplyPatchOperation(bucket.records[rec_it->second].data, op, loaded_mods, out_error);
}

void DataPipeline::Freeze() {
    if (m_stage == DataStage::Frozen) return;
    for (auto& [name, bucket] : m_categories) {
        (void)name;
        std::ranges::sort(bucket.records,
                          [](const PrototypeRecord& a, const PrototypeRecord& b) noexcept { return a.id < b.id; });
        bucket.by_id.clear();
        bucket.by_id.reserve(bucket.records.size());
        for (usize i = 0u; i < bucket.records.size(); ++i) {
            bucket.records[i].runtime_id = static_cast<u32>(i);
            bucket.by_id.emplace(bucket.records[i].str_id, i);
        }
    }
    m_stage = DataStage::Frozen;
}

const PrototypeRecord* DataPipeline::Find(StrView category, StrID id) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return nullptr;
    const auto rec_it = cat_it->second.by_id.find(id);
    if (rec_it == cat_it->second.by_id.end()) return nullptr;
    return &cat_it->second.records[rec_it->second];
}

const PrototypeRecord* DataPipeline::Find(StrView category, StrView id) const noexcept {
    return Find(category, StrID{id});
}

const PrototypeRecord* DataPipeline::FindByRuntimeId(StrView category, u32 runtime_id) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return nullptr;
    if (runtime_id >= cat_it->second.records.size()) return nullptr;
    return &cat_it->second.records[runtime_id];
}

Span<const PrototypeRecord> DataPipeline::Category(StrView category) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end() || cat_it->second.records.empty()) return {};
    return Span<const PrototypeRecord>{cat_it->second.records.data(), cat_it->second.records.size()};
}

} // namespace core::rules
