#pragma once

#include <bof3/view/spell_visuals.hpp>
#include <engine/core/strings.hpp>

#include <ankerl/unordered_dense.h>
#include <functional>
#include <vector>

namespace core {
class SemanticVfs;
}
namespace io {
class Mount;
}

namespace bof3::visuals {
using ::core::Opt;
using ::core::Str;
using ::core::StrView;

struct AreaLighting {
    Opt<sdk::ColorRGBA> ambient;
    Opt<sdk::ColorRGBA> key;
    Opt<f32> time;
    void Apply(sdk::SceneEnvironment& env) const noexcept {
        if (ambient) env.ambient_color = *ambient;
        if (key) env.sun_color = *key;
        if (time) env.time_of_day = *time;
    }
};

struct Presentation {
    ankerl::unordered_dense::map<u32, AreaLighting> lighting;
    std::vector<SpellVisualRecipe> spells;

    void ApplyLighting(u32 area, sdk::SceneEnvironment& env) const noexcept {
        if (env.hd_lighting) {
            if (const auto it = lighting.find(area); it != lighting.end()) it->second.Apply(env);
        }
    }

    [[nodiscard]] const SpellVisualRecipe& Spell(u32 id) const noexcept {
        return spells.empty() ? kSpellVisualRecipes[id] : spells[id];
    }
};

struct AssetLayer {
    const io::Mount& pack;
    const ::core::SemanticVfs& vfs;
    StrView prefix;
};
using AssetVisitor = std::function<::core::Expected<void, Str>(const AssetLayer&, StrView)>;

[[nodiscard]] ::core::Expected<Presentation, Str> LoadPresentation(const sdk::HostServiceTable* services,
                                                                   ::core::Span<const Str> entries,
                                                                   const AssetVisitor& visit = {});
} // namespace bof3::visuals
