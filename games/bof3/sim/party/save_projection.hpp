#pragma once

// Pure value-struct projection between PartySimulationState and the PS1 retail
// 0x10B0-byte SaveData payload / 0x2000-byte single-block memory-card file frame.
// Memcard container (.mcr) framing stays cleanly in bof3::assets::formats adapters/tests.

#include <bof3/data/prototype_schema.hpp>
#include <bof3/sim/party/party_state.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::sim_party {

using ::core::Expected;

inline constexpr usize kRetailSaveHeaderSize = 0x200u;
inline constexpr usize kRetailSaveBlockSize = 0x10B0u;
inline constexpr usize kRetailSaveFileSize = kRetailSaveHeaderSize + kRetailSaveBlockSize;
inline constexpr usize kRetailSaveSlotPayloadSize = 0x2000u;
inline constexpr usize kRetailSaveChecksumOffset = 0x070u;
inline constexpr u32 kSidecarMagic = 0x50533342u; // "B3SP"
inline constexpr u32 kSidecarVersion = 1u;

struct SaveBlockImage {
    std::array<u8, kRetailSaveBlockSize> retail_block{};
    u16 checksum = 0u;
    std::vector<u8> extended_sidecar{};
};

[[nodiscard]] u16 ComputeRetailSaveChecksum(Span<const u8> block_bytes) noexcept;
[[nodiscard]] bool VerifyRetailSaveChecksum(Span<const u8> block_bytes) noexcept;

// Projects PartySimulationState into an exact 0x10B0-byte retail SaveData image
// with PS1 checksum and optional lossless modern sidecar when uncapped values exist.
void ProjectToSaveImage(const PartySimulationState& state, SaveBlockImage& out);

// Restores PartySimulationState from a verified SaveBlockImage (rebuilding derived stats).
[[nodiscard]] Expected<void, Str> RestoreFromSaveImage(const SaveBlockImage& image, PartySimulationState& out,
                                                       const data::PrototypeCatalog* catalog = nullptr);

// Packs a SaveBlockImage into an 8 KiB single-block PS1 memory card payload ('SC' header + SaveData + optional tail).
[[nodiscard]] std::vector<u8> PackMemcardFileFrame(const SaveBlockImage& image, StrView title = "BOF3",
                                                   u8 icon_type = 0x13u, u8 block_count = 1u);

// Unpacks and verifies an 8 KiB PS1 memory card file payload into a SaveBlockImage.
[[nodiscard]] Expected<SaveBlockImage, Str> UnpackMemcardFileFrame(Span<const u8> frame_bytes);

} // namespace bof3::sim_party
