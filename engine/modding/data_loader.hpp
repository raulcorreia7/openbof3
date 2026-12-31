#pragma once

// VFS-backed three-stage DataPipeline loader:
//   1. Register:   data/prototypes/<category>.json
//   2. Patch:      data/patches/*.json
//   3. FinalFixes: data/final-fixes/*.json
//   4. Freeze:     compacts string IDs into dense deterministic u32 runtime IDs.

#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <functional>
#include <vector>

namespace modding {

struct DataLoadSummary {
    core::usize prototype_files = 0u;
    core::usize patch_files = 0u;
    core::usize final_fix_files = 0u;
    core::usize prototypes_registered = 0u;
    core::usize patches_applied = 0u;
    core::usize patches_skipped = 0u;
};

[[nodiscard]] core::Expected<DataLoadSummary, core::Str>
LoadDataPipelineFromVfs(const io::Vfs& vfs, const core::StringSet& active_mod_ids,
                        core::rules::DataPipeline& out_pipeline);

// Live runtime data session supporting mid-session Unfreeze / Extend / Patch / Remove / Restore /
// Refreeze / atomic Mutate with append-only tombstoned monotonic runtime IDs, re-entrancy-guarded
// resync callbacks, and deterministic live-mutation delta serialization.
class LiveDataSession {
public:
    using ResyncHook = std::function<void(const core::rules::DataPipeline&, core::u64 generation)>;

    [[nodiscard]] core::Expected<DataLoadSummary, core::Str> LoadFromVfs(const io::Vfs& vfs,
                                                                         const core::StringSet& active_mod_ids);

    void SetResyncHook(ResyncHook hook) { m_resync_hook = std::move(hook); }
    [[nodiscard]] bool Frozen() const noexcept { return m_frozen; }
    [[nodiscard]] core::u64 Generation() const noexcept { return m_generation; }
    [[nodiscard]] const core::rules::DataPipeline& Pipeline() const noexcept { return m_pipeline; }

    void Unfreeze() noexcept;
    bool Refreeze();

    [[nodiscard]] core::Expected<void, core::Str> Extend(core::StrView category, core::StrView id,
                                                         core::json::Value value);
    [[nodiscard]] core::Expected<void, core::Str> Patch(core::StrView category, core::StrView id,
                                                        const core::rules::PatchOperation& op);
    bool Remove(core::StrView category, core::StrView id);
    bool Restore(core::StrView category, core::StrView id);
    bool RestoreAll();

    [[nodiscard]] core::Expected<bool, core::Str> Mutate(const std::function<core::Expected<void, core::Str>()>& fn);

    [[nodiscard]] core::Expected<std::vector<core::byte>, core::Str> SerializeLiveMutations() const;
    [[nodiscard]] core::Expected<void, core::Str> DeserializeLiveMutations(core::ByteSpan encoded);

    [[nodiscard]] std::vector<core::Str> Categories() const;
    [[nodiscard]] std::vector<core::Str> Ids(core::StrView category) const;
    [[nodiscard]] const core::rules::PrototypeRecord* Find(core::StrView category, core::StrView id) const noexcept;

private:
    using RecordMap = core::StringMap<core::json::Value>;
    using CategoryMap = core::StringMap<RecordMap>;

    void SyncPipelineInPlace();
    void DispatchResyncGuarded();

    CategoryMap m_baseline{};
    CategoryMap m_current{};
    core::StringSet m_known_categories{};
    core::StringSet m_active_mods{};
    core::rules::DataPipeline m_pipeline{};
    ResyncHook m_resync_hook{};
    core::u64 m_generation = 0u;
    core::u64 m_synced_generation = 0u;
    bool m_frozen = true;
    bool m_in_resync = false;
    bool m_resync_pending = false;
};

} // namespace modding
