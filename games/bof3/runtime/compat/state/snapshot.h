#pragma once

#include "compat/compat_platform.hpp"

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace psx {

inline constexpr usize kSnapshotMagicSize = 8;
inline constexpr usize kChunkIDSize = 4;
inline constexpr std::array<char, kSnapshotMagicSize> kSnapshotMagic = {'B', 'O', 'F', '3', 'S', 'N', 'A', 'P'};
inline constexpr u32 kSnapshotFormatVersion = 1;
inline constexpr usize kSnapshotHeaderSize = 32;
inline constexpr usize kSnapshotChunkHeaderSize = 12;
inline constexpr usize kMaxSnapshotChunkBytes = 64U * 1024U * 1024U;
inline constexpr u32 kMaxSnapshotChunkCount = 1024U;
inline constexpr u32 kSnapshotMetaVersion = 1U;
inline constexpr usize kSnapshotMetaBytes = 16U;

struct SnapshotMeta {
    u32 abi_version = kSnapshotMetaVersion;
    u32 pointer_width = static_cast<u32>(sizeof(void*));
    u32 image_count = 0U;
    u32 frame = 0U;
};

[[nodiscard]] std::array<u8, kSnapshotMetaBytes> EncodeSnapshotMeta(const SnapshotMeta& meta) noexcept;
[[nodiscard]] bool DecodeSnapshotMeta(std::span<const u8> data, SnapshotMeta& out) noexcept;

struct ChunkID {
    std::array<char, kChunkIDSize> bytes{};

    [[nodiscard]] constexpr std::string_view View() const { return {bytes.data(), bytes.size()}; }

    [[nodiscard]] constexpr bool operator==(const ChunkID&) const = default;
    [[nodiscard]] constexpr auto operator<=>(const ChunkID&) const = default;
};

[[nodiscard]] constexpr ChunkID MakeChunkID(char a, char b, char c, char d) {
    return ChunkID{{a, b, c, d}};
}

inline constexpr ChunkID kChunkRam = MakeChunkID('M', 'R', 'A', 'M');
inline constexpr ChunkID kChunkScratch = MakeChunkID('S', 'C', 'R', 'P');
inline constexpr ChunkID kChunkVRAM = MakeChunkID('V', 'R', 'A', 'M');
inline constexpr ChunkID kChunkGPU = MakeChunkID('G', 'P', 'U', 'S');
inline constexpr ChunkID kChunkSPU = MakeChunkID('S', 'P', 'U', 'S');
inline constexpr ChunkID kChunkCd = MakeChunkID('C', 'D', 'R', 'V');
inline constexpr ChunkID kChunkKernel = MakeChunkID('K', 'R', 'N', 'L');
inline constexpr ChunkID kChunkCoros = MakeChunkID('C', 'O', 'R', 'O');
inline constexpr ChunkID kChunkImages = MakeChunkID('I', 'M', 'G', 'S');
inline constexpr ChunkID kChunkMeta = MakeChunkID('M', 'E', 'T', 'A');
inline constexpr ChunkID kChunkResident = MakeChunkID('R', 'B', 'S', 'S');
inline constexpr ChunkID kChunkMemCard = MakeChunkID('M', 'C', 'R', 'D');
inline constexpr ChunkID kChunkSnd = MakeChunkID('S', 'N', 'D', 'S');
inline constexpr ChunkID kChunkPluginEvents = MakeChunkID('P', 'E', 'V', 'T');
inline constexpr ChunkID kChunkRules = MakeChunkID('R', 'U', 'L', 'E');
inline constexpr ChunkID kChunkLowRam = MakeChunkID('L', 'R', 'A', 'M');
inline constexpr ChunkID kChunkXa = MakeChunkID('X', 'A', 'D', 'E');
inline constexpr ChunkID kChunkGPUExt = MakeChunkID('G', 'E', 'X', 'T');
inline constexpr ChunkID kChunkSceneOwners = MakeChunkID('O', 'W', 'N', 'R');

enum class SnapshotError : u8 {
    Ok = 0,
    TruncatedHeader,
    BadMagic,
    UnsupportedVersion,
    TooManyChunks,
    OversizedChunk,
    TruncatedChunk,
    TrailingData,
    DuplicateChunk,
    NotAtBoundary,
    InvalidPayload,
    RulesMismatch,
};

[[nodiscard]] std::string_view SnapshotErrorString(SnapshotError error);

template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] std::array<u8, sizeof(T)> PodToBytes(const T& value) noexcept {
    std::array<u8, sizeof(T)> bytes{};
    psx::compat::MemoryCopy(bytes.data(), &value, sizeof(T));
    return bytes;
}

struct SnapshotHeader {
    u32 format_version = kSnapshotFormatVersion;
    u32 flags = 0;
    u64 vsync_count = 0;
    u32 chunk_count = 0;
    u32 payload_crc32 = 0;
};

struct SnapshotChunkView {
    ChunkID id{};
    u32 version = 0;
    std::span<const u8> data;
};

struct SnapshotChunk {
    ChunkID id{};
    u32 version = 1;
    std::vector<u8> data;
};

class SnapshotWriter {
public:
    explicit SnapshotWriter(u64 vsync_count = 0, u32 flags = 0);

    void AttachBuffer(std::span<u8> storage) noexcept;
    void Reset(u64 vsync_count = 0, u32 flags = 0);

    [[nodiscard]] SnapshotError AddChunk(const ChunkID& id, std::span<const u8> data, u32 chunk_version = 1);

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] SnapshotError AddPod(const ChunkID& id, const T& value, u32 chunk_version = 1) {
        return AddChunk(id, PodToBytes(value), chunk_version);
    }

    [[nodiscard]] u32 ChunkCount() const { return static_cast<u32>(m_chunk_ids.size()); }

    [[nodiscard]] std::vector<u8> Finish(bool skip_crc = false) const;
    void FinishInto(std::vector<u8>& out, bool skip_crc = false) const;
    [[nodiscard]] std::span<const u8> FinishInPlace(bool skip_crc = false);

private:
    u64 m_vsync_count = 0;
    u32 m_flags = 0;
    std::vector<ChunkID> m_chunk_ids;
    std::vector<u8> m_payload;
    std::span<u8> m_ext_storage;
    usize m_ext_used = 0U;
};

class SnapshotReader {
public:
    [[nodiscard]] static SnapshotError Open(std::span<const u8> bytes, SnapshotReader& out);

    [[nodiscard]] const SnapshotHeader& Header() const { return m_header; }

    [[nodiscard]] std::span<const SnapshotChunkView> Chunks() const { return m_chunks; }

    [[nodiscard]] std::optional<SnapshotChunkView> FindChunk(const ChunkID& id) const;

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] bool ReadPod(const ChunkID& id, T& out, u32* out_version = nullptr) const {
        const auto chunk = FindChunk(id);
        if (!chunk.has_value() || chunk->data.size() != sizeof(T)) {
            return false;
        }
        psx::compat::MemoryCopy(&out, chunk->data.data(), sizeof(T));
        if (out_version != nullptr) {
            *out_version = chunk->version;
        }
        return true;
    }

private:
    SnapshotHeader m_header{};
    std::vector<SnapshotChunkView> m_chunks;
};

class SnapshotArchive {
public:
    SnapshotArchive() = default;
    explicit SnapshotArchive(u64 vsync_count, u32 flags = 0);

    [[nodiscard]] SnapshotError AddChunk(const ChunkID& id, std::span<const u8> data, u32 chunk_version = 1);

    template <typename T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] SnapshotError AddPod(const ChunkID& id, const T& value, u32 chunk_version = 1) {
        return AddChunk(id, PodToBytes(value), chunk_version);
    }

    [[nodiscard]] const SnapshotHeader& Header() const { return m_header; }

    [[nodiscard]] std::span<const SnapshotChunk> Chunks() const { return m_chunks; }

    [[nodiscard]] const SnapshotChunk* FindChunk(const ChunkID& id) const;

    [[nodiscard]] SnapshotError Serialize(std::vector<u8>& out) const;
    [[nodiscard]] static SnapshotError Parse(std::span<const u8> bytes, SnapshotArchive& out);

private:
    SnapshotHeader m_header{};
    std::vector<SnapshotChunk> m_chunks;
};

} // namespace psx
