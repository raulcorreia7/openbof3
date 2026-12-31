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
        PrototypeRecord& rec = bucket.records[it->second];
        rec.data = std::move(data);
        rec.active = true;
        return {};
    }
    const auto rid = static_cast<u32>(bucket.records.size());
    bucket.records.push_back(PrototypeRecord{
        .category = Str{category},
        .id = Str{id},
        .str_id = key,
        .runtime_id = rid,
        .active = true,
        .data = std::move(data),
    });
    bucket.by_id.emplace(key, rid);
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
    if (rec_it == bucket.by_id.end() || !bucket.records[rec_it->second].active) {
        SetError(out_error, "prototype id not found");
        return PatchResult::Failed;
    }
    return ApplyPatchOperation(bucket.records[rec_it->second].data, op, loaded_mods, out_error);
}

bool DataPipeline::Remove(StrView category, StrView id) noexcept {
    if (m_stage == DataStage::Frozen) return false;
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return false;
    CategoryBucket& bucket = cat_it->second;
    const auto rec_it = bucket.by_id.find(StrID{id});
    if (rec_it == bucket.by_id.end() || !bucket.records[rec_it->second].active) return false;
    // Tombstone in place so live monotonic runtime_id handles remain permanently valid.
    bucket.records[rec_it->second].active = false;
    return true;
}

void DataPipeline::Freeze() {
    m_stage = DataStage::Frozen;
}

void DataPipeline::Unfreeze() noexcept {
    if (m_stage == DataStage::Frozen) m_stage = DataStage::FinalFixes;
}

const PrototypeRecord* DataPipeline::Find(StrView category, StrID id) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return nullptr;
    const auto rec_it = cat_it->second.by_id.find(id);
    if (rec_it == cat_it->second.by_id.end()) return nullptr;
    const PrototypeRecord& rec = cat_it->second.records[rec_it->second];
    return rec.active ? &rec : nullptr;
}

const PrototypeRecord* DataPipeline::Find(StrView category, StrView id) const noexcept {
    return Find(category, StrID{id});
}

const PrototypeRecord* DataPipeline::FindByRuntimeId(StrView category, u32 runtime_id) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return nullptr;
    if (runtime_id >= cat_it->second.records.size()) return nullptr;
    const PrototypeRecord& rec = cat_it->second.records[runtime_id];
    return rec.active ? &rec : nullptr;
}

Opt<u32> DataPipeline::FindRuntimeId(StrView category, StrView id) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end()) return std::nullopt;
    const auto rec_it = cat_it->second.by_id.find(StrID{id});
    return rec_it != cat_it->second.by_id.end() ? Opt<u32>{rec_it->second} : std::nullopt;
}

bool DataPipeline::IsActive(StrView category, StrView id) const noexcept {
    return Find(category, StrID{id}) != nullptr;
}

Span<const PrototypeRecord> DataPipeline::Category(StrView category) const noexcept {
    const auto cat_it = m_categories.find(category);
    if (cat_it == m_categories.end() || cat_it->second.records.empty()) return {};
    return Span<const PrototypeRecord>{cat_it->second.records.data(), cat_it->second.records.size()};
}

} // namespace core::rules
