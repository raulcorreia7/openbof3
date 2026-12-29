#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/core/bytes.hpp>

#include <stdexcept>

namespace bof3::assets::import::actors {

constexpr u32 kOverlayBase = bof3::assets::formats::kUsaAddresses.modules[6];
constexpr usize kAreaDirectoryOffset = 0xe9974u; // SLUS_004.22, including EXE header.
constexpr usize kFieldHeaderBytes = 68u;

inline ByteSpan Region(ByteSpan bytes, usize offset, usize size) {
    if (offset > bytes.size() || size > bytes.size() - offset) throw std::runtime_error("truncated field overlay");
    return bytes.subspan(offset, size);
}

inline u32 Octet(ByteSpan data, usize i) noexcept {
    return std::to_integer<u32>(data[i]);
}

inline u16 Little(ByteSpan data, usize i) noexcept {
    return core::LoadLe<u16>(data.data() + i);
}

inline u16 Big(ByteSpan data, usize i) noexcept {
    return core::LoadBe<u16>(data.data() + i);
}

inline usize OffsetOf(ByteSpan data, usize i) {
    const auto address = core::LoadLe<u32>(data.data() + i);
    if (!address) return 0;
    if (address < kOverlayBase) throw std::runtime_error("invalid field pointer");
    return address - kOverlayBase;
}

inline bool Inside(const bof3::FieldMap& area, Vec2 p) noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(area.width) && p.y < static_cast<f32>(area.height);
}

void DecodeAreaModels(const bof3::assets::formats::EmiArchive& archive, ByteSpan module, ByteSpan header, usize hdr_off,
                      const bof3::assets::formats::WordGrid& stage_texture, Span<const u16> stage_palette,
                      bof3::FieldMap& area);

void ApplyReward(bof3::Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept;
void DecodePortals(bof3::FieldMap& area, ByteSpan module, ByteSpan header);
void DecodeInteractions(bof3::FieldMap& area, ByteSpan module, ByteSpan header);
void DecodeSetupLists(bof3::FieldMap& area, ByteSpan module, ByteSpan header, usize hdr_off);
std::vector<u8> ExtractActorScriptBytes(u32 family, ByteSpan row, ByteSpan module, ByteSpan header, usize hdr_off);

} // namespace bof3::assets::import::actors
