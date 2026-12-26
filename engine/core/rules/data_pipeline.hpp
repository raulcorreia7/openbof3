#pragma once

// Three-stage startup DataPipeline (Register -> Patch -> FinalFixes -> Frozen).
// Mods extend string-ID prototypes, apply surgical PatchOperations across layers,
// then freeze deterministically into dense u32 runtime IDs per category.

#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/rules/patch_operation.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace core::rules {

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
    void Freeze();

    [[nodiscard]] const PrototypeRecord* Find(StrView category, StrID id) const noexcept;
    [[nodiscard]] const PrototypeRecord* Find(StrView category, StrView id) const noexcept;
    [[nodiscard]] const PrototypeRecord* FindByRuntimeId(StrView category, u32 runtime_id) const noexcept;
    [[nodiscard]] Span<const PrototypeRecord> Category(StrView category) const noexcept;

private:
    struct CategoryBucket {
        std::vector<PrototypeRecord> records{};
        ankerl::unordered_dense::map<StrID, usize> by_id{};
    };

    DataStage m_stage = DataStage::Register;
    StringMap<CategoryBucket> m_categories{};
};

} // namespace core::rules
