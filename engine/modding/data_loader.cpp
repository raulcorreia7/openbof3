#include <engine/core/json/json.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/modding/data_loader.hpp>

#include <algorithm>
#include <limits>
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

} // namespace modding
