#include <engine/sim/save_schema.hpp>

#include <algorithm>
#include <utility>

namespace sim {

StrView save_schema_error_name(SaveSchemaError error) noexcept {
    switch (error) {
    case SaveSchemaError::BadMagic:
        return "bad magic";
    case SaveSchemaError::UnsupportedSchema:
        return "unsupported schema";
    case SaveSchemaError::Truncated:
        return "truncated";
    case SaveSchemaError::ChecksumMismatch:
        return "checksum mismatch";
    case SaveSchemaError::DuplicateKey:
        return "duplicate key";
    case SaveSchemaError::DuplicateMod:
        return "duplicate mod";
    case SaveSchemaError::InvalidModRef:
        return "invalid mod reference";
    case SaveSchemaError::InvalidRecord:
        return "invalid record";
    case SaveSchemaError::SizeLimitExceeded:
        return "size limit exceeded";
    }
    return "unknown";
}

const SaveRecord* SaveEnvelope::find_record(StrView id) const noexcept {
    const auto it = std::ranges::find_if(records, [id](const SaveRecord& rec) { return rec.id == id; });
    return it == records.end() ? nullptr : &(*it);
}

SaveRecord* SaveEnvelope::find_record(StrView id) noexcept {
    const auto it = std::ranges::find_if(records, [id](const SaveRecord& rec) { return rec.id == id; });
    return it == records.end() ? nullptr : &(*it);
}

Expected<void, SaveSchemaError> SaveEnvelope::upsert_record(SaveRecord record) {
    if (record.id.empty()) return std::unexpected(SaveSchemaError::InvalidRecord);
    if (auto* existing = find_record(record.id)) {
        *existing = std::move(record);
        return {};
    }
    records.push_back(std::move(record));
    return {};
}

bool SaveEnvelope::remove_record(StrView id) noexcept {
    return std::erase_if(records, [id](const SaveRecord& rec) { return rec.id == id; }) != 0u;
}

SaveModDiffReport SaveEnvelope::diff(Span<SaveModRef> active_mods) const {
    return diff_mods(mods, active_mods);
}

SaveModDiffReport diff_mods(Span<SaveModRef> saved_mods, Span<SaveModRef> active_mods) {
    std::vector<const SaveModRef*> saved_sorted;
    saved_sorted.reserve(saved_mods.size());
    for (const auto& mod : saved_mods) saved_sorted.push_back(&mod);
    std::ranges::sort(saved_sorted, [](const SaveModRef* a, const SaveModRef* b) { return a->pack_id < b->pack_id; });

    std::vector<const SaveModRef*> active_sorted;
    active_sorted.reserve(active_mods.size());
    for (const auto& mod : active_mods) active_sorted.push_back(&mod);
    std::ranges::sort(active_sorted, [](const SaveModRef* a, const SaveModRef* b) { return a->pack_id < b->pack_id; });

    SaveModDiffReport report;
    usize si = 0u;
    usize ai = 0u;
    while (si < saved_sorted.size() && ai < active_sorted.size()) {
        const SaveModRef& saved = *saved_sorted[si];
        const SaveModRef& active = *active_sorted[ai];
        if (saved.pack_id < active.pack_id) {
            report.missing.push_back(SaveModDiffEntry{SaveModDiffKind::Missing, saved.pack_id, saved, std::nullopt});
            ++si;
        } else if (active.pack_id < saved.pack_id) {
            report.added.push_back(SaveModDiffEntry{SaveModDiffKind::Added, active.pack_id, std::nullopt, active});
            ++ai;
        } else {
            if (saved.version != active.version || saved.sha256 != active.sha256) {
                report.changed.push_back(SaveModDiffEntry{SaveModDiffKind::Changed, saved.pack_id, saved, active});
            }
            ++si;
            ++ai;
        }
    }
    while (si < saved_sorted.size()) {
        const SaveModRef& saved = *saved_sorted[si++];
        report.missing.push_back(SaveModDiffEntry{SaveModDiffKind::Missing, saved.pack_id, saved, std::nullopt});
    }
    while (ai < active_sorted.size()) {
        const SaveModRef& active = *active_sorted[ai++];
        report.added.push_back(SaveModDiffEntry{SaveModDiffKind::Added, active.pack_id, std::nullopt, active});
    }
    return report;
}

} // namespace sim
