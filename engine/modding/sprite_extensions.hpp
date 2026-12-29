#pragma once

// Generic media/sprite_extensions/<pack>/extensions.json (schema 1) mod-pack loader and query registry.

#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace modding {

struct SpriteJointBox {
    u16 u = 0u;
    u16 v = 0u;
    u16 size = 0u;
    constexpr bool operator==(const SpriteJointBox&) const noexcept = default;
};

struct SpriteExtensionTile {
    Str id;
    SpriteJointBox parent_joint;
    Opt<SpriteJointBox> unless_present;
    i32 rel_x = 0;
    i32 rel_y = 0;
    u32 w = 0u;
    u32 h = 0u;
    Str file_1x;
    Str file_4x;

    [[nodiscard]] StrView SelectFile(bool high_res) const noexcept;
};

struct SpriteExtensionPack {
    Str pack_name;
    std::vector<u32> areas;
    std::vector<SpriteExtensionTile> tiles;
};

[[nodiscard]] Expected<SpriteExtensionPack, Str> ParseSpriteExtensionsJson(StrView pack_name, StrView json_text);

class SpriteExtensionRegistry {
public:
    Expected<usize, Str> LoadFromVfs(const io::Vfs& vfs);
    void RegisterPack(SpriteExtensionPack pack);

    [[nodiscard]] std::vector<const SpriteExtensionTile*>
    QueryActiveTiles(u32 area_id, SpriteJointBox parent_joint, Span<const SpriteJointBox> present_joints) const;

    [[nodiscard]] usize PackCount() const noexcept { return m_pack_count; }

private:
    struct AreaEntries {
        std::vector<SpriteExtensionTile> tiles;
        StringMap<usize> index_by_id;
    };

    ankerl::unordered_dense::map<u32, AreaEntries> m_areas;
    usize m_pack_count = 0u;
};

} // namespace modding
