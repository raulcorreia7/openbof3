#pragma once

// Three-stage startup + live DataPipeline (Register -> Patch -> FinalFixes -> Frozen).
// Mods extend string-ID prototypes, apply surgical PatchOperations across layers,
// and preserve append-only tombstoned monotonic u32 runtime IDs across live edits/refreezes.

#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <vector>

namespace core::rules {

struct PatchOperation;
enum class PatchResult : u8;

enum class DataStage : u8 {
    Register,
    Patch,
    FinalFixes,
    Frozen,
};

struct PrototypeRecord {
    Str category{};
    Str id{};
    StrID str_id{};
    u32 runtime_id = 0u;
    bool active = true;
    json::Value data{};
};

class DataPipeline {
public:
    DataPipeline() = default;

    [[nodiscard]] DataStage Stage() const noexcept { return m_stage; }
    bool AdvanceStage(DataStage next) noexcept;

    [[nodiscard]] Expected<void, Str> Extend(StrView category, StrView id, json::Value data);
    [[nodiscard]] PatchResult Patch(StrView category, StrView id, const PatchOperation& op,
                                    const StringSet& loaded_mods, Str* out_error = nullptr);
    bool Remove(StrView category, StrView id) noexcept;
    void Freeze();
    void Unfreeze() noexcept;

    [[nodiscard]] const PrototypeRecord* Find(StrView category, StrID id) const noexcept;
    [[nodiscard]] const PrototypeRecord* Find(StrView category, StrView id) const noexcept;
    [[nodiscard]] const PrototypeRecord* FindByRuntimeId(StrView category, u32 runtime_id) const noexcept;
    [[nodiscard]] Opt<u32> FindRuntimeId(StrView category, StrView id) const noexcept;
    [[nodiscard]] bool IsActive(StrView category, StrView id) const noexcept;
    [[nodiscard]] Span<const PrototypeRecord> Category(StrView category) const noexcept;

private:
    struct CategoryBucket {
        std::vector<PrototypeRecord> records{};
        ankerl::unordered_dense::map<StrID, u32> by_id{};
    };

    DataStage m_stage = DataStage::Register;
    StringMap<CategoryBucket> m_categories{};
};

} // namespace core::rules
