#pragma once

#include <bof3/content.hpp>

namespace bof3 {
[[nodiscard]] bool world_map_is_fairy_village(usize destination, usize selected) noexcept;
usize world_map_step(const GameContent& content, usize destination, u32 keys, usize& selected, usize& spot);
void draw_world_map(engine::sim::HostBridge& host, const GameContent& content, usize destination, f32 scale,
                    u32 chapter, usize selected, usize spot, Span<const FieldMap> mod_areas = {});
} // namespace bof3
