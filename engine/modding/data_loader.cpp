#include <engine/core/bytes.hpp>
#include <engine/core/json/json.hpp>
#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/sha256.hpp>
#include <engine/modding/data_loader.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <vector>

namespace modding {

namespace {

constexpr core::usize kMaxDataFileBytes = std::numeric_limits<core::usize>::max();

[[nodiscard]] core::Opt<core::rules::PatchOpKind> ParsePatchOpKind(core::StrView name) noexcept {
    if (name == "add") return core::rules::PatchOpKind::Add;
    if (name == "replace") return core::rules::PatchOpKind::Replace;
    if (name == "remove") return core::rules::PatchOpKind::Remove;
    if (name == "append") return core::rules::PatchOpKind::Append;
    return std::nullopt;
}

[[nodiscard]] core::Expected<std::vector<core::Str>, core::Str> ListSortedJsonFiles(const io::Vfs& vfs,
                                                                                    core::StrView dir) {
    const auto listed = vfs.List(dir);
    if (!listed) {
        if (listed.error() == io::VfsError::NotFound) return std::vector<core::Str>{};
        return std::unexpected(core::Str{"failed to list "} + core::Str{dir} + ": " +
                               core::Str{io::VfsErrorName(listed.error())});
    }
    std::vector<core::Str> files;
    for (const io::DirEntry& entry : *listed) {
        if (entry.directory) continue;
        if (entry.name.ends_with(".json")) {
            files.push_back(entry.name);
        }
    }
    std::ranges::sort(files);
    return files;
}

[[nodiscard]] core::Expected<core::json::Value, core::Str> ReadJsonFile(const io::Vfs& vfs, core::StrView path) {
    const auto text = io::ReadText(vfs, path, kMaxDataFileBytes);
    if (!text) {
        return std::unexpected(core::Str{"failed to read "} + core::Str{path} + ": " +
                               core::Str{io::VfsErrorName(text.error())});
    }
    auto parsed = core::json::ParseText(*text);
    if (!parsed) {
        return std::unexpected(core::Str{"invalid JSON in "} + core::Str{path} + ": " + parsed.error());
    }
    return std::move(*parsed);
}

[[nodiscard]] core::Expected<core::usize, core::Str> RegisterPrototypeFile(const io::Vfs& vfs, core::StrView filename,
                                                                           core::rules::DataPipeline& pipeline) {
    const core::Str full_path = core::Str{"data/prototypes/"} + core::Str{filename};
    const core::StrView category = filename.substr(0u, filename.size() - 5u);
    auto doc = ReadJsonFile(vfs, full_path);
    if (!doc) return std::unexpected(std::move(doc.error()));

    core::usize count = 0u;
    if (const auto* obj = doc->AsObject()) {
        for (const auto& [id, val] : *obj) {
            if (auto res = pipeline.Extend(category, id, val); !res) {
                return std::unexpected(full_path + ": " + res.error());
            }
            ++count;
        }
        return count;
    }
    if (const auto* arr = doc->AsArray()) {
        for (const auto& item : *arr) {
            const auto* id_val = item.find("id");
            if (id_val == nullptr) {
                return std::unexpected(full_path + ": array prototype missing non-empty string 'id'");
            }
            const auto id_str = id_val->AsString();
            if (!id_str || id_str->empty()) {
                return std::unexpected(full_path + ": array prototype missing non-empty string 'id'");
            }
            if (auto res = pipeline.Extend(category, *id_str, item); !res) {
                return std::unexpected(full_path + ": " + res.error());
            }
            ++count;
        }
        return count;
    }
    return std::unexpected(full_path + ": expected top-level JSON object or array");
}

[[nodiscard]] core::Expected<void, core::Str> ApplySinglePatchEntry(const core::json::Value& entry, core::StrView path,
                                                                    const core::StringSet& active_mod_ids,
                                                                    core::rules::DataPipeline& pipeline,
                                                                    DataLoadSummary& summary) {
    const auto* cat_val = entry.find("category");
    const auto* id_val = entry.find("id");
    const auto* op_val = entry.find("op");
    const auto* field_val = entry.find("path");
    if (cat_val == nullptr || id_val == nullptr || op_val == nullptr || field_val == nullptr) {
        return std::unexpected(core::Str{path} + ": patch entry requires string fields category, id, op, path");
    }
    const auto cat = cat_val->AsString();
    const auto id = id_val->AsString();
    const auto op_str = op_val->AsString();
    const auto field = field_val->AsString();
    if (!cat || !id || !op_str || !field) {
        return std::unexpected(core::Str{path} + ": patch entry requires string fields category, id, op, path");
    }
    const auto kind = ParsePatchOpKind(*op_str);
    if (!kind) {
        return std::unexpected(core::Str{path} + ": unknown patch op '" + core::Str{*op_str} + "'");
    }

    core::rules::PatchOperation op{};
    op.op = *kind;
    op.field_path = core::Str{*field};
    if (const auto* val = entry.find("value")) {
        op.value = *val;
    }
    if (const auto* cond = entry.find("when_mod_loaded")) {
        if (const auto cond_str = cond->AsString()) {
            op.when_mod_loaded = core::Str{*cond_str};
        }
    }

    core::Str err;
    const auto result = pipeline.Patch(*cat, *id, op, active_mod_ids, &err);
    if (result == core::rules::PatchResult::Failed) {
        return std::unexpected(core::Str{path} + ": " + err);
    }
    if (result == core::rules::PatchResult::Applied) {
        ++summary.patches_applied;
    } else {
        ++summary.patches_skipped;
    }
    return {};
}

[[nodiscard]] core::Expected<core::usize, core::Str> ApplyPatchDirectory(const io::Vfs& vfs, core::StrView dir,
                                                                         const core::StringSet& active_mod_ids,
                                                                         core::rules::DataPipeline& pipeline,
                                                                         DataLoadSummary& summary) {
    auto files = ListSortedJsonFiles(vfs, dir);
    if (!files) return std::unexpected(std::move(files.error()));

    for (const core::Str& filename : *files) {
        const core::Str full_path = core::Str{dir} + "/" + filename;
        auto doc = ReadJsonFile(vfs, full_path);
        if (!doc) return std::unexpected(std::move(doc.error()));
        if (const auto* arr = doc->AsArray()) {
            for (const auto& entry : *arr) {
                if (auto res = ApplySinglePatchEntry(entry, full_path, active_mod_ids, pipeline, summary); !res) {
                    return std::unexpected(std::move(res.error()));
                }
            }
        } else if (doc->IsObject()) {
            if (auto res = ApplySinglePatchEntry(*doc, full_path, active_mod_ids, pipeline, summary); !res) {
                return std::unexpected(std::move(res.error()));
            }
        } else {
            return std::unexpected(full_path + ": expected JSON object or array of patches");
        }
    }
    return files->size();
}

} // namespace

core::Expected<DataLoadSummary, core::Str> LoadDataPipelineFromVfs(const io::Vfs& vfs,
                                                                   const core::StringSet& active_mod_ids,
                                                                   core::rules::DataPipeline& out_pipeline) {
    DataLoadSummary summary{};
    if (out_pipeline.Stage() != core::rules::DataStage::Register) {
        return std::unexpected(core::Str{"DataPipeline must be in Register stage before loading"});
    }

    auto proto_files = ListSortedJsonFiles(vfs, "data/prototypes");
    if (!proto_files) return std::unexpected(std::move(proto_files.error()));
    summary.prototype_files = proto_files->size();
    for (const core::Str& filename : *proto_files) {
        auto registered = RegisterPrototypeFile(vfs, filename, out_pipeline);
        if (!registered) return std::unexpected(std::move(registered.error()));
        summary.prototypes_registered += *registered;
    }

    (void)out_pipeline.AdvanceStage(core::rules::DataStage::Patch);
    auto patch_files = ApplyPatchDirectory(vfs, "data/patches", active_mod_ids, out_pipeline, summary);
    if (!patch_files) return std::unexpected(std::move(patch_files.error()));
    summary.patch_files = *patch_files;

    (void)out_pipeline.AdvanceStage(core::rules::DataStage::FinalFixes);
    auto fix_files = ApplyPatchDirectory(vfs, "data/final-fixes", active_mod_ids, out_pipeline, summary);
    if (!fix_files) return std::unexpected(std::move(fix_files.error()));
    summary.final_fix_files = *fix_files;

    out_pipeline.Freeze();
    return summary;
}

core::Expected<DataLoadSummary, core::Str> LiveDataSession::LoadFromVfs(const io::Vfs& vfs,
                                                                        const core::StringSet& active_mod_ids) {
    core::rules::DataPipeline loaded{};
    auto summary = LoadDataPipelineFromVfs(vfs, active_mod_ids, loaded);
    if (!summary) return std::unexpected(std::move(summary.error()));

    CategoryMap snapshot{};
    auto proto_files = ListSortedJsonFiles(vfs, "data/prototypes");
    if (!proto_files) return std::unexpected(std::move(proto_files.error()));
    for (const core::Str& filename : *proto_files) {
        const core::StrView category = core::StrView{filename}.substr(0u, filename.size() - 5u);
        auto& bucket = snapshot[core::Str{category}];
        for (const core::rules::PrototypeRecord& rec : loaded.Category(category)) {
            if (rec.active) bucket.insert_or_assign(rec.id, rec.data);
        }
    }

    m_active_mods = active_mod_ids;
    m_known_categories.clear();
    for (const auto& [cat, _] : snapshot) m_known_categories.insert(cat);
    m_baseline = snapshot;
    m_current = std::move(snapshot);
    m_pipeline = std::move(loaded);
    m_frozen = true;
    ++m_generation;
    m_synced_generation = m_generation;
    DispatchResyncGuarded();
    return summary;
}

void LiveDataSession::Unfreeze() noexcept {
    m_frozen = false;
}

void LiveDataSession::SyncPipelineInPlace() {
    m_pipeline.Unfreeze();
    std::vector<core::Str> all_cats;
    core::StringSet seen_cats;
    auto push_cat = [&](const core::Str& cat) {
        if (seen_cats.insert(cat).second) all_cats.push_back(cat);
    };
    for (const auto& [cat, _] : m_baseline) push_cat(cat);
    for (const auto& [cat, _] : m_current) push_cat(cat);
    for (const core::Str& cat : m_known_categories) push_cat(cat);
    std::ranges::sort(all_cats);
    for (const core::Str& cat : all_cats) {
        const auto cur_it = m_current.find(cat);
        // Tombstone removed records in place (never shifts or reuses runtime_id).
        for (const core::rules::PrototypeRecord& rec : m_pipeline.Category(cat)) {
            if (rec.active && (cur_it == m_current.end() || !cur_it->second.contains(rec.id))) {
                (void)m_pipeline.Remove(cat, rec.id);
            }
        }
        if (cur_it == m_current.end()) continue;
        std::vector<core::Str> ids;
        ids.reserve(cur_it->second.size());
        for (const auto& [id, _] : cur_it->second) ids.push_back(id);
        std::ranges::sort(ids);
        for (const core::Str& id : ids) {
            (void)m_pipeline.Extend(cat, id, cur_it->second.at(id));
        }
    }
    m_pipeline.Freeze();
}

void LiveDataSession::DispatchResyncGuarded() {
    if (!m_resync_hook) return;
    if (m_in_resync) {
        m_resync_pending = true;
        return;
    }
    m_in_resync = true;
    auto clear_guard = core::raii::MakeScopeExit([this] {
        m_in_resync = false;
        m_resync_pending = false;
    });
    constexpr core::u32 kMaxResyncPasses = 16u;
    for (core::u32 pass = 0u; pass < kMaxResyncPasses; ++pass) {
        m_resync_pending = false;
        m_resync_hook(m_pipeline, m_generation);
        if (!m_resync_pending) break;
    }
}

bool LiveDataSession::Refreeze() {
    m_frozen = true;
    if (m_generation == m_synced_generation) return false;
    SyncPipelineInPlace();
    m_synced_generation = m_generation;
    DispatchResyncGuarded();
    return true;
}

core::Expected<void, core::Str> LiveDataSession::Extend(core::StrView category, core::StrView id,
                                                        core::json::Value value) {
    if (m_frozen) return std::unexpected(core::Str{"LiveDataSession is frozen"});
    if (category.empty() || id.empty()) {
        return std::unexpected(core::Str{"category and id must be non-empty"});
    }
    m_known_categories.insert(core::Str{category});
    m_current[core::Str{category}].insert_or_assign(core::Str{id}, std::move(value));
    ++m_generation;
    return {};
}

core::Expected<void, core::Str> LiveDataSession::Patch(core::StrView category, core::StrView id,
                                                       const core::rules::PatchOperation& op) {
    if (m_frozen) return std::unexpected(core::Str{"LiveDataSession is frozen"});
    const auto cit = m_current.find(category);
    if (cit == m_current.end()) return std::unexpected(core::Str{"unknown category"});
    const auto it = cit->second.find(id);
    if (it == cit->second.end()) return std::unexpected(core::Str{"unknown prototype id"});

    core::rules::DataPipeline single{};
    if (auto ext = single.Extend(category, id, it->second); !ext) return ext;
    (void)single.AdvanceStage(core::rules::DataStage::Patch);
    core::Str err{};
    const auto res = single.Patch(category, id, op, m_active_mods, &err);
    if (res == core::rules::PatchResult::Failed) return std::unexpected(std::move(err));
    if (res == core::rules::PatchResult::Applied) {
        if (const auto* updated = single.Find(category, id)) {
            it->second = updated->data;
            ++m_generation;
        }
    }
    return {};
}

bool LiveDataSession::Remove(core::StrView category, core::StrView id) {
    if (m_frozen) return false;
    const auto cit = m_current.find(category);
    if (cit == m_current.end()) return false;
    const bool erased = cit->second.erase(core::Str{id}) > 0u;
    if (erased) {
        if (cit->second.empty()) m_current.erase(cit);
        ++m_generation;
    }
    return erased;
}

bool LiveDataSession::Restore(core::StrView category, core::StrView id) {
    if (m_frozen || category.empty() || id.empty()) return false;
    if (const auto bcat = m_baseline.find(category); bcat != m_baseline.end()) {
        if (const auto bit = bcat->second.find(id); bit != bcat->second.end()) {
            m_current[core::Str{category}].insert_or_assign(core::Str{id}, bit->second);
            ++m_generation;
            return true;
        }
    }
    return Remove(category, id);
}

bool LiveDataSession::RestoreAll() {
    if (m_frozen) return false;
    m_current = m_baseline;
    ++m_generation;
    return true;
}

core::Expected<bool, core::Str> LiveDataSession::Mutate(const std::function<core::Expected<void, core::Str>()>& fn) {
    if (!fn) return std::unexpected(core::Str{"mutation callback is null"});
    CategoryMap rollback_current = m_current;
    const core::u64 rollback_gen = m_generation;
    const bool was_frozen = m_frozen;
    m_frozen = false;

    auto res = fn();
    if (!res) {
        m_current = std::move(rollback_current);
        m_generation = rollback_gen;
        m_frozen = was_frozen;
        return std::unexpected(std::move(res.error()));
    }
    if (was_frozen) {
        return Refreeze();
    }
    return false;
}

std::vector<core::Str> LiveDataSession::Categories() const {
    std::vector<core::Str> cats;
    cats.reserve(m_current.size());
    for (const auto& [cat, records] : m_current) {
        if (!records.empty()) cats.push_back(cat);
    }
    std::ranges::sort(cats);
    return cats;
}

std::vector<core::Str> LiveDataSession::Ids(core::StrView category) const {
    std::vector<core::Str> ids;
    const auto cit = m_current.find(category);
    if (cit == m_current.end()) return ids;
    ids.reserve(cit->second.size());
    for (const auto& [id, _] : cit->second) ids.push_back(id);
    std::ranges::sort(ids);
    return ids;
}

namespace {

constexpr core::u32 kLiveDeltaMagic = 0x444C444Du; // "MDLD"
constexpr core::u32 kLiveDeltaVersionV1 = 1u;
constexpr core::u32 kLiveDeltaVersion = 2u;

void AppendStr(std::vector<core::byte>& out, core::StrView s) {
    core::AppendLe(out, static_cast<core::u32>(s.size()));
    const auto bytes = std::as_bytes(std::span{s.data(), s.size()});
    out.insert(out.end(), bytes.begin(), bytes.end());
}

[[nodiscard]] bool ReadStr(core::ByteReader& r, core::Str& out) {
    const auto len = r.Le<core::u32>();
    if (!len) return false;
    const auto slice = r.Take(*len);
    if (!slice) return false;
    out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
    return true;
}

void WriteJsonValueCanonical(core::json::Writer& writer, const core::json::Value& val) {
    if (val.IsNull()) {
        writer.NullValue();
    } else if (const auto b = val.AsBool(); b.has_value()) {
        writer.value(*b);
    } else if (const auto* iv = std::get_if<core::i64>(&val.data)) {
        writer.value(*iv);
    } else if (const auto* uv = std::get_if<core::u64>(&val.data)) {
        writer.value(*uv);
    } else if (const auto* dv = std::get_if<core::f64>(&val.data)) {
        writer.value(*dv);
    } else if (const auto s = val.AsString(); s.has_value()) {
        writer.value(*s);
    } else if (const auto* arr = val.AsArray()) {
        writer.BeginArray();
        for (const auto& elem : *arr) WriteJsonValueCanonical(writer, elem);
        writer.EndArray();
    } else if (const auto* obj = val.AsObject()) {
        std::vector<const std::pair<core::Str, core::json::Value>*> sorted;
        sorted.reserve(obj->size());
        for (const auto& kv : *obj) sorted.push_back(&kv);
        std::ranges::sort(sorted, [](const auto* a, const auto* b) { return a->first < b->first; });
        writer.BeginObject();
        for (const auto* kv : sorted) {
            writer.Key(kv->first);
            WriteJsonValueCanonical(writer, kv->second);
        }
        writer.EndObject();
    }
}

[[nodiscard]] core::Str SerializeJsonCanonical(const core::json::Value& val) {
    core::json::Writer writer{};
    WriteJsonValueCanonical(writer, val);
    return writer.Take();
}

} // namespace

core::Expected<std::vector<core::byte>, core::Str> LiveDataSession::SerializeLiveMutations() const {
    std::vector<std::pair<core::Str, core::Str>> removed;
    std::vector<std::tuple<core::Str, core::Str, core::Str>> upserted;

    std::vector<core::Str> cats;
    core::StringSet seen_cats;
    auto push_cat = [&](const core::Str& cat) {
        if (seen_cats.insert(cat).second) cats.push_back(cat);
    };
    for (const auto& [cat, _] : m_baseline) push_cat(cat);
    for (const auto& [cat, _] : m_current) push_cat(cat);
    for (const core::Str& cat : m_known_categories) push_cat(cat);
    std::ranges::sort(cats);

    for (const core::Str& cat : cats) {
        const auto bit = m_baseline.find(cat);
        const auto cit = m_current.find(cat);
        if (bit != m_baseline.end()) {
            std::vector<core::Str> base_ids;
            for (const auto& [id, _] : bit->second) base_ids.push_back(id);
            std::ranges::sort(base_ids);
            for (const core::Str& id : base_ids) {
                if (cit == m_current.end() || !cit->second.contains(id)) {
                    removed.emplace_back(cat, id);
                }
            }
        }
        if (cit != m_current.end()) {
            std::vector<core::Str> cur_ids;
            for (const auto& [id, _] : cit->second) cur_ids.push_back(id);
            std::ranges::sort(cur_ids);
            for (const core::Str& id : cur_ids) {
                const core::Str cur_json = SerializeJsonCanonical(cit->second.at(id));
                bool differs = true;
                if (bit != m_baseline.end()) {
                    if (const auto base_rec = bit->second.find(id); base_rec != bit->second.end()) {
                        differs = (SerializeJsonCanonical(base_rec->second) != cur_json);
                    }
                }
                if (differs) upserted.emplace_back(cat, id, cur_json);
            }
        }
    }

    // Preserve exact append-only DataPipeline slot order (including tombstoned runtime_id records).
    std::vector<std::pair<core::Str, core::Span<const core::rules::PrototypeRecord>>> registry_cats;
    for (const core::Str& cat : cats) {
        const auto records = m_pipeline.Category(cat);
        if (!records.empty()) registry_cats.emplace_back(cat, records);
    }

    std::vector<core::byte> out;
    core::AppendLe(out, kLiveDeltaMagic);
    core::AppendLe(out, kLiveDeltaVersion);
    core::AppendLe(out, static_cast<core::u32>(removed.size()));
    for (const auto& [cat, id] : removed) {
        AppendStr(out, cat);
        AppendStr(out, id);
    }
    core::AppendLe(out, static_cast<core::u32>(upserted.size()));
    for (const auto& [cat, id, json_text] : upserted) {
        AppendStr(out, cat);
        AppendStr(out, id);
        AppendStr(out, json_text);
    }
    core::AppendLe(out, static_cast<core::u32>(registry_cats.size()));
    for (const auto& [cat, records] : registry_cats) {
        AppendStr(out, cat);
        core::AppendLe(out, static_cast<core::u32>(records.size()));
        for (const core::rules::PrototypeRecord& rec : records) {
            AppendStr(out, rec.id);
            out.push_back(static_cast<core::byte>(rec.active ? 1u : 0u));
        }
    }
    const core::SHA256Digest digest = core::Sha256(core::ByteSpan{out});
    const auto dbytes = std::as_bytes(std::span{digest});
    out.insert(out.end(), dbytes.begin(), dbytes.end());
    return out;
}

namespace {

struct StagedRegistrySlot {
    core::Str id;
    bool active = false;
};

using StagedRegistryCategory = std::pair<core::Str, std::vector<StagedRegistrySlot>>;

[[nodiscard]] core::Expected<core::ByteSpan, core::Str> VerifyLiveDeltaEnvelope(core::ByteSpan encoded) {
    if (encoded.size() < core::kSha256DigestSize + sizeof(core::u32) * 4u) {
        return std::unexpected(core::Str{"live mutation delta truncated"});
    }
    const core::ByteSpan payload = encoded.subspan(0u, encoded.size() - core::kSha256DigestSize);
    const core::ByteSpan trailer = encoded.subspan(encoded.size() - core::kSha256DigestSize);
    const core::SHA256Digest expected = core::Sha256(payload);
    if (std::memcmp(expected.data(), trailer.data(), core::kSha256DigestSize) != 0) {
        return std::unexpected(core::Str{"live mutation delta checksum mismatch"});
    }
    return payload;
}

[[nodiscard]] core::Expected<void, core::Str> ApplyDeltaRemovals(core::ByteReader& r, auto& staged) {
    const auto rem_count = r.Le<core::u32>();
    if (!rem_count) return std::unexpected(core::Str{"truncated removal count"});
    for (core::u32 i = 0u; i < *rem_count; ++i) {
        core::Str cat, id;
        if (!ReadStr(r, cat) || !ReadStr(r, id)) return std::unexpected(core::Str{"truncated removal entry"});
        if (const auto cit = staged.find(cat); cit != staged.end()) {
            cit->second.erase(id);
            if (cit->second.empty()) staged.erase(cit);
        }
    }
    return {};
}

[[nodiscard]] core::Expected<void, core::Str> ApplyDeltaUpserts(core::ByteReader& r, auto& staged) {
    const auto ups_count = r.Le<core::u32>();
    if (!ups_count) return std::unexpected(core::Str{"truncated upsert count"});
    for (core::u32 i = 0u; i < *ups_count; ++i) {
        core::Str cat, id, json_text;
        if (!ReadStr(r, cat) || !ReadStr(r, id) || !ReadStr(r, json_text)) {
            return std::unexpected(core::Str{"truncated upsert entry"});
        }
        auto val = core::json::ParseText(json_text);
        if (!val) return std::unexpected(core::Str{"invalid JSON in live mutation delta: "} + val.error());
        staged[cat].insert_or_assign(id, std::move(*val));
    }
    return {};
}

[[nodiscard]] core::Expected<StagedRegistryCategory, core::Str> ReadDeltaRegistryCategory(core::ByteReader& r) {
    core::Str cat;
    if (!ReadStr(r, cat) || cat.empty()) {
        return std::unexpected(core::Str{"invalid registry category entry"});
    }
    const auto rec_count = r.Le<core::u32>();
    if (!rec_count) return std::unexpected(core::Str{"truncated registry record count"});
    std::vector<StagedRegistrySlot> slots;
    slots.reserve(*rec_count);
    for (core::u32 ri = 0u; ri < *rec_count; ++ri) {
        core::Str id;
        if (!ReadStr(r, id) || id.empty()) {
            return std::unexpected(core::Str{"invalid registry slot entry"});
        }
        const auto active_byte = r.Take(1u);
        if (!active_byte) return std::unexpected(core::Str{"truncated registry active flag"});
        const auto active_u8 = static_cast<core::u8>((*active_byte)[0]);
        if (active_u8 > 1u) return std::unexpected(core::Str{"invalid registry active flag"});
        slots.push_back(StagedRegistrySlot{std::move(id), active_u8 != 0u});
    }
    return StagedRegistryCategory{std::move(cat), std::move(slots)};
}

[[nodiscard]] core::Expected<std::vector<StagedRegistryCategory>, core::Str> ReadDeltaRegistry(core::ByteReader& r) {
    const auto reg_cat_count = r.Le<core::u32>();
    if (!reg_cat_count) return std::unexpected(core::Str{"truncated registry category count"});
    std::vector<StagedRegistryCategory> staged_registry;
    staged_registry.reserve(*reg_cat_count);
    for (core::u32 ci = 0u; ci < *reg_cat_count; ++ci) {
        auto cat = ReadDeltaRegistryCategory(r);
        if (!cat) return std::unexpected(std::move(cat.error()));
        staged_registry.push_back(std::move(*cat));
    }
    return staged_registry;
}

[[nodiscard]] core::Expected<void, core::Str>
ApplyStagedRegistryToPipeline(const std::vector<StagedRegistryCategory>& staged_registry, const auto& staged,
                              core::rules::DataPipeline& next_pipeline, core::StringSet& next_known_categories) {
    next_pipeline.Unfreeze();
    for (const auto& [cat, slots] : staged_registry) {
        next_known_categories.insert(cat);
        const auto cur_it = staged.find(cat);
        for (const StagedRegistrySlot& slot : slots) {
            core::json::Value data{};
            if (cur_it != staged.end()) {
                if (const auto rec_it = cur_it->second.find(slot.id); rec_it != cur_it->second.end()) {
                    data = rec_it->second;
                }
            }
            if (auto ext = next_pipeline.Extend(cat, slot.id, std::move(data)); !ext) {
                return std::unexpected(std::move(ext.error()));
            }
            if (!slot.active || cur_it == staged.end() || !cur_it->second.contains(slot.id)) {
                (void)next_pipeline.Remove(cat, slot.id);
            }
        }
    }
    next_pipeline.Freeze();
    return {};
}

} // namespace

core::Expected<void, core::Str> LiveDataSession::DeserializeLiveMutations(core::ByteSpan encoded) {
    const auto payload = VerifyLiveDeltaEnvelope(encoded);
    if (!payload) return std::unexpected(payload.error());

    core::ByteReader r{*payload};
    const auto magic = r.Le<core::u32>();
    const auto version = r.Le<core::u32>();
    if (!magic || *magic != kLiveDeltaMagic || !version ||
        (*version != kLiveDeltaVersionV1 && *version != kLiveDeltaVersion)) {
        return std::unexpected(core::Str{"invalid live mutation delta header"});
    }

    CategoryMap staged = m_baseline;
    if (auto ok = ApplyDeltaRemovals(r, staged); !ok) return std::unexpected(std::move(ok.error()));
    if (auto ok = ApplyDeltaUpserts(r, staged); !ok) return std::unexpected(std::move(ok.error()));

    std::vector<StagedRegistryCategory> staged_registry;
    if (*version == kLiveDeltaVersion) {
        auto reg = ReadDeltaRegistry(r);
        if (!reg) return std::unexpected(std::move(reg.error()));
        staged_registry = std::move(*reg);
    }
    if (r.Remaining() != 0u) return std::unexpected(core::Str{"trailing bytes in live mutation delta"});

    core::rules::DataPipeline next_pipeline = m_pipeline;
    core::StringSet next_known_categories = m_known_categories;
    for (const auto& [cat, _] : staged) next_known_categories.insert(cat);
    if (!staged_registry.empty()) {
        if (auto ok = ApplyStagedRegistryToPipeline(staged_registry, staged, next_pipeline, next_known_categories);
            !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    }

    m_pipeline = std::move(next_pipeline);
    m_known_categories = std::move(next_known_categories);
    m_current = std::move(staged);
    ++m_generation;
    SyncPipelineInPlace();
    m_synced_generation = m_generation;
    m_frozen = true;
    DispatchResyncGuarded();
    return {};
}

const core::rules::PrototypeRecord* LiveDataSession::Find(core::StrView category, core::StrView id) const noexcept {
    return m_pipeline.Find(category, id);
}

} // namespace modding
