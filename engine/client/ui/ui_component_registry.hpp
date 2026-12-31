#pragma once

// Backend-agnostic declarative UI component registry supporting parameterized
// <component name="..."> / <template name="..."> definitions, {{prop.key|default}}
// substitution, <slot /> child projection, cycle-safe expansion, and pack teardown.

#include <engine/client/ui/overlay_stack.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace client::ui {

inline constexpr core::u32 kDefaultComponentMaxDepth = 8u;

struct ComponentDef {
    core::Str tag_name{};
    core::Str body_markup{};
    core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId;
    core::u64 generation = kBuiltinOverlayGeneration;
};

class ComponentRegistry {
public:
    bool RegisterFromMarkup(core::StrView fallback_name, core::StrView raw_markup,
                            core::u32 owner_pack_id = kBuiltinOverlayOwnerPackId,
                            core::u64 generation = kBuiltinOverlayGeneration);
    core::usize RemoveByOwner(core::u32 owner_pack_id, core::u64 generation);
    void Clear() noexcept;

    [[nodiscard]] bool HasComponent(core::StrView tag_name) const noexcept;
    [[nodiscard]] const ComponentDef* Find(core::StrView tag_name) const noexcept;
    [[nodiscard]] core::usize Count() const noexcept { return m_components.size(); }

    [[nodiscard]] core::Str ExpandMarkup(core::StrView source_markup,
                                         core::u32 max_depth = kDefaultComponentMaxDepth) const;

    [[nodiscard]] static core::Str NormalizeTagName(core::StrView raw_name);

private:
    [[nodiscard]] core::Str ExpandPass(core::StrView source, core::u32 depth, core::u32 max_depth) const;

    core::StringMap<ComponentDef> m_components{};
};

} // namespace client::ui
