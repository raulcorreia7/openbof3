#pragma once

#include <bof3/content.hpp>
#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/texture.hpp>
#include <engine/base/bytes.hpp>

#include <stdexcept>

namespace bof3::importer::actors {

constexpr u32 kOverlayBase = bof3::retail::usa_addresses.modules[6];
constexpr usize kAreaDirectoryOffset = 0xe9974u; // SLUS_004.22, including EXE header.
constexpr usize kFieldHeaderBytes = 68u;

inline ByteSpan region(ByteSpan bytes, usize offset, usize size) {
    if (offset > bytes.size() || size > bytes.size() - offset) throw std::runtime_error("truncated field overlay");
    return bytes.subspan(offset, size);
}

inline u32 octet(ByteSpan data, usize i) noexcept {
    return std::to_integer<u32>(data[i]);
}

inline u16 little(ByteSpan data, usize i) noexcept {
    return core::load_le<u16>(data.data() + i);
}

inline u16 big(ByteSpan data, usize i) noexcept {
    return core::load_be<u16>(data.data() + i);
}

inline usize offset_of(ByteSpan data, usize i) {
    const auto address = core::load_le<u32>(data.data() + i);
    if (!address) return 0;
    if (address < kOverlayBase) throw std::runtime_error("invalid field pointer");
    return address - kOverlayBase;
}

inline bool inside(const bof3::FieldMap& area, Vec2 p) noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(area.width) && p.y < static_cast<f32>(area.height);
}

void decode_area_models(const bof3::retail::EmiArchive& archive, ByteSpan module, ByteSpan header, usize hdr_off,
                        const bof3::retail::WordGrid& stage_texture, Span<const u16> stage_palette,
                        bof3::FieldMap& area);

void apply_reward(bof3::Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept;
void decode_portals(bof3::FieldMap& area, ByteSpan module, ByteSpan header);
void decode_interactions(bof3::FieldMap& area, ByteSpan module, ByteSpan header);

} // namespace bof3::importer::actors
