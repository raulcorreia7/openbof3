#include "compat/state/snapshot.h"

#include "compat/compat_platform.hpp"
#include "gpu/video.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace psx {
namespace {
// Fixed little-endian v1 layout, including the reserved final byte.
using Reg = GPURegisters;
constexpr std::array kGPUWords{&Reg::disp_x,       &Reg::disp_y,        &Reg::disp_w,        &Reg::disp_h,
                               &Reg::disp_horiz,   &Reg::draw_offset_x, &Reg::draw_offset_y, &Reg::area_start_x,
                               &Reg::area_start_y, &Reg::area_end_x,    &Reg::area_end_y};
constexpr std::array kGPUFlags{&Reg::disp_on,     &Reg::display_rgb24, &Reg::tex_flip_x, &Reg::tex_flip_y,
                               &Reg::dither_flag, &Reg::set_mask,      &Reg::check_mask};
constexpr usize kWindowOffset = kGPUWords.size() * sizeof(u32);
constexpr usize kPageOffset = kWindowOffset + sizeof(u32);
constexpr usize kFlagsOffset = kPageOffset + sizeof(u16);
constexpr usize kGPUBytes = kFlagsOffset + sizeof(u16);

bool ValidRegisters(const GPURegisters& state) noexcept {
    // Reversed drawing corners disable drawing and are valid register values.
    const auto valid_corner = [](int x, int y) {
        return static_cast<unsigned>(x) < kCanonicalVRAMWidth && static_cast<unsigned>(y) < kCanonicalVRAMHeight;
    };
    constexpr int kOffsetLimit = 1024;
    return valid_corner(state.area_start_x, state.area_start_y) && valid_corner(state.area_end_x, state.area_end_y) &&
           valid_corner(state.disp_x, state.disp_y) && state.draw_offset_x >= -kOffsetLimit &&
           state.draw_offset_x < kOffsetLimit && state.draw_offset_y >= -kOffsetLimit &&
           state.draw_offset_y < kOffsetLimit && state.disp_w > 0 &&
           std::cmp_less_equal(state.disp_w, kCanonicalVRAMWidth) && state.disp_h > 0 &&
           std::cmp_less_equal(state.disp_h, kCanonicalVRAMHeight);
}
} // namespace

bool GPURegisters::Encode(std::vector<u8>& gpu) const {
    if (!ValidRegisters(*this)) {
        return false;
    }
    gpu.resize(kGPUBytes);
    for (usize i = 0; i < kGPUWords.size(); ++i) {
        psx::compat::WriteLe32(gpu.data() + (i * sizeof(u32)), static_cast<u32>(this->*kGPUWords[i]));
    }
    psx::compat::WriteLe32(gpu.data() + kWindowOffset, cur_twin);
    psx::compat::WriteLe16(gpu.data() + kPageOffset, cur_tpage);
    u16 flags = 0U;
    for (usize i = 0; i < kGPUFlags.size(); ++i) {
        flags |= static_cast<u16>((this->*kGPUFlags[i] ? 1U : 0U) << i);
    }
    psx::compat::WriteLe16(gpu.data() + kFlagsOffset, flags);
    return true;
}

std::optional<GPURegisters> GPURegisters::Decode(std::span<const u8> vram, std::span<const u8> gpu) noexcept {
    if (vram.size() != kCanonicalVRAMBytes || gpu.size() != kGPUBytes) {
        return std::nullopt;
    }
    GPURegisters state{};
    for (usize i = 0; i < kGPUWords.size(); ++i) {
        state.*kGPUWords[i] = static_cast<i32>(psx::compat::ReadLe32(gpu.data() + (i * sizeof(u32))));
    }
    state.cur_twin = psx::compat::ReadLe32(gpu.data() + kWindowOffset);
    state.cur_tpage = psx::compat::ReadLe16(gpu.data() + kPageOffset);
    const auto flags = psx::compat::ReadLe16(gpu.data() + kFlagsOffset);
    if ((flags >> kGPUFlags.size()) != 0U || !ValidRegisters(state)) {
        return std::nullopt;
    }
    for (usize i = 0; i < kGPUFlags.size(); ++i) {
        state.*kGPUFlags[i] = (flags & (1U << i)) != 0U;
    }
    return state;
}

namespace {
constexpr usize kMaxSnapshotPayloadBytes = usize{256U} * 1024U * 1024U;

constexpr usize kHeaderVersionOffset = 8;
constexpr usize kHeaderFlagsOffset = 12;
constexpr usize kHeaderVsyncOffset = 16;
constexpr usize kHeaderChunkCountOffset = 24;
constexpr usize kHeaderCrcOffset = 28;
constexpr usize kChunkSizeOffset = 4;
constexpr usize kChunkVersionOffset = 8;
constexpr usize kMetaPointerWidthOffset = 4U;
constexpr usize kMetaImageCountOffset = 8U;
constexpr usize kMetaFrameOffset = 12U;
constexpr u32 kCrc32Poly = 0xEDB88320U;
constexpr u32 kCrc32Init = 0xFFFFFFFFU;
constexpr usize kBitsPerByte = 8U;

constexpr usize kCrc32Entries = 1U << kBitsPerByte;

consteval std::array<u32, kCrc32Entries> MakeCrc32Table() {
    std::array<u32, kCrc32Entries> table{};
    for (usize index = 0U; index < table.size(); ++index) {
        auto entry = static_cast<u32>(index);
        for (usize b = 0U; b < kBitsPerByte; ++b) {
            const u32 mask = (entry & 1U) != 0U ? kCrc32Poly : 0U;
            entry = (entry >> 1U) ^ mask;
        }
        table[index] = entry;
    }
    return table;
}

// Slicing-by-eight lets each byte in a word use an independent lookup.
// Slice n advances a byte's CRC through n more zero bytes.
constexpr usize kCrcSlices = sizeof(u64);
constexpr auto kCrcTables = [] {
    std::array<std::array<u32, kCrc32Entries>, kCrcSlices> tables{};
    tables[0] = MakeCrc32Table();
    for (usize n = 1U; n < tables.size(); ++n) {
        for (usize i = 0U; i < kCrc32Entries; ++i) {
            const auto prior = tables[n - 1U][i];
            tables[n][i] = (prior >> kBitsPerByte) ^ tables[0][static_cast<u8>(prior)];
        }
    }
    return tables;
}();

u32 ComputePayloadCrc32(std::span<const u8> payload) noexcept {
    u32 crc = kCrc32Init;
    while (payload.size() >= kCrcSlices) {
        const auto word = psx::compat::ReadLe64(payload.data()) ^ crc;
        crc = 0U;
        for (usize i = 0U; i < kCrcSlices; ++i) {
            const auto byte = static_cast<u8>(word >> (i * kBitsPerByte));
            crc ^= kCrcTables[kCrcSlices - 1U - i][byte];
        }
        payload = payload.subspan(kCrcSlices);
    }
    for (const u8 byte : payload) {
        const auto index = static_cast<u8>(crc ^ byte);
        crc = (crc >> kBitsPerByte) ^ kCrcTables[0][index];
    }
    return ~crc;
}

bool HasChunkID(std::span<const ChunkID> ids, const ChunkID& target) {
    return std::ranges::find(ids, target) != ids.end();
}

bool HasChunkViewID(std::span<const SnapshotChunkView> chunks, const ChunkID& target) {
    return std::ranges::any_of(chunks, [&target](const SnapshotChunkView& chunk) { return chunk.id == target; });
}

SnapshotError ParseHeader(std::span<const u8> bytes, SnapshotHeader& out) {
    if (bytes.size() < kSnapshotHeaderSize) {
        return SnapshotError::TruncatedHeader;
    }
    if (std::memcmp(bytes.data(), kSnapshotMagic.data(), kSnapshotMagic.size()) != 0) {
        return SnapshotError::BadMagic;
    }
    out.format_version = psx::compat::ReadLe32(bytes.data() + kHeaderVersionOffset);
    if (out.format_version != kSnapshotFormatVersion) {
        return SnapshotError::UnsupportedVersion;
    }
    out.flags = psx::compat::ReadLe32(bytes.data() + kHeaderFlagsOffset);
    out.vsync_count = psx::compat::ReadLe64(bytes.data() + kHeaderVsyncOffset);
    out.chunk_count = psx::compat::ReadLe32(bytes.data() + kHeaderChunkCountOffset);
    out.payload_crc32 = psx::compat::ReadLe32(bytes.data() + kHeaderCrcOffset);
    if (out.chunk_count > kMaxSnapshotChunkCount) {
        return SnapshotError::TooManyChunks;
    }
    return SnapshotError::Ok;
}

SnapshotError ParseNextChunk(std::span<const u8> payload, usize& offset, std::vector<SnapshotChunkView>& chunks) {
    if (payload.size() - offset < kSnapshotChunkHeaderSize) {
        return SnapshotError::TruncatedChunk;
    }
    ChunkID id{};
    psx::compat::MemoryCopy(id.bytes.data(), payload.data() + offset, id.bytes.size());
    const u32 byte_size = psx::compat::ReadLe32(payload.data() + offset + kChunkSizeOffset);
    const u32 chunk_version = psx::compat::ReadLe32(payload.data() + offset + kChunkVersionOffset);
    offset += kSnapshotChunkHeaderSize;

    if (byte_size > kMaxSnapshotChunkBytes) {
        return SnapshotError::OversizedChunk;
    }
    if (byte_size > payload.size() - offset) {
        return SnapshotError::TruncatedChunk;
    }
    if (HasChunkViewID(chunks, id)) {
        return SnapshotError::DuplicateChunk;
    }
    chunks.push_back(SnapshotChunkView{
        .id = id,
        .version = chunk_version,
        .data = payload.subspan(offset, byte_size),
    });
    offset += byte_size;
    return SnapshotError::Ok;
}

} // namespace

std::array<u8, kSnapshotMetaBytes> EncodeSnapshotMeta(const SnapshotMeta& meta) noexcept {
    std::array<u8, kSnapshotMetaBytes> bytes{};
    psx::compat::WriteInt<u32, false>(bytes.data(), meta.abi_version);
    psx::compat::WriteInt<u32, false>(bytes.data() + kMetaPointerWidthOffset, meta.pointer_width);
    psx::compat::WriteInt<u32, false>(bytes.data() + kMetaImageCountOffset, meta.image_count);
    psx::compat::WriteInt<u32, false>(bytes.data() + kMetaFrameOffset, meta.frame);
    return bytes;
}

bool DecodeSnapshotMeta(std::span<const u8> data, SnapshotMeta& out) noexcept {
    if (data.size() != kSnapshotMetaBytes) {
        return false;
    }
    out.abi_version = psx::compat::ReadLe32(data.data());
    out.pointer_width = psx::compat::ReadLe32(data.data() + kMetaPointerWidthOffset);
    out.image_count = psx::compat::ReadLe32(data.data() + kMetaImageCountOffset);
    out.frame = psx::compat::ReadLe32(data.data() + kMetaFrameOffset);
    return true;
}

std::string_view SnapshotErrorString(SnapshotError error) {
    switch (error) {
    case SnapshotError::Ok:
        return "ok";
    case SnapshotError::TruncatedHeader:
        return "snapshot truncated before end of header";
    case SnapshotError::BadMagic:
        return "snapshot header magic mismatch";
    case SnapshotError::UnsupportedVersion:
        return "unsupported snapshot format version";
    case SnapshotError::TooManyChunks:
        return "snapshot chunk count exceeds maximum limit";
    case SnapshotError::OversizedChunk:
        return "snapshot chunk size exceeds maximum limit";
    case SnapshotError::TruncatedChunk:
        return "snapshot truncated inside chunk";
    case SnapshotError::TrailingData:
        return "unexpected trailing bytes after final chunk";
    case SnapshotError::DuplicateChunk:
        return "duplicate snapshot chunk id";
    case SnapshotError::NotAtBoundary:
        return "cannot capture or restore snapshot while an exec program, overlay transfer, or "
               "worker thread is active";
    case SnapshotError::RulesMismatch:
        return "match the saved gameplay settings, script mods and seed first";
    case SnapshotError::InvalidPayload:
        return "snapshot chunk payload is missing, malformed, or incompatible";
    }
    return "unknown snapshot error";
}

SnapshotWriter::SnapshotWriter(u64 vsync_count, u32 flags) : m_vsync_count(vsync_count), m_flags(flags) {}

void SnapshotWriter::AttachBuffer(std::span<u8> storage) noexcept {
    m_ext_storage = storage;
    m_ext_used = storage.size() >= kSnapshotHeaderSize ? kSnapshotHeaderSize : 0U;
}

void SnapshotWriter::Reset(u64 vsync_count, u32 flags) {
    m_vsync_count = vsync_count;
    m_flags = flags;
    m_chunk_ids.clear();
    m_payload.clear();
    m_ext_used = m_ext_storage.size() >= kSnapshotHeaderSize ? kSnapshotHeaderSize : 0U;
}

SnapshotError SnapshotWriter::AddChunk(const ChunkID& id, std::span<const u8> data, u32 chunk_version) {
    if (m_chunk_ids.size() >= kMaxSnapshotChunkCount) {
        return SnapshotError::TooManyChunks;
    }
    if (HasChunkID(m_chunk_ids, id)) {
        return SnapshotError::DuplicateChunk;
    }
    if (data.size() > kMaxSnapshotChunkBytes) {
        return SnapshotError::OversizedChunk;
    }
    const usize record_bytes = kSnapshotChunkHeaderSize + data.size();
    if (!m_ext_storage.empty()) {
        if (m_ext_used < kSnapshotHeaderSize || record_bytes > m_ext_storage.size() - m_ext_used) {
            return SnapshotError::OversizedChunk;
        }
        m_chunk_ids.push_back(id);
        u8* dst = m_ext_storage.data() + m_ext_used;
        psx::compat::MemoryCopy(dst, id.bytes.data(), id.bytes.size());
        psx::compat::WriteInt<u32, false>(dst + kChunkSizeOffset, static_cast<u32>(data.size()));
        psx::compat::WriteInt<u32, false>(dst + kChunkVersionOffset, chunk_version);
        if (!data.empty()) {
            psx::compat::MemoryCopy(dst + kSnapshotChunkHeaderSize, data.data(), data.size());
        }
        m_ext_used += record_bytes;
        return SnapshotError::Ok;
    }
    if (record_bytes > kMaxSnapshotPayloadBytes - m_payload.size()) {
        return SnapshotError::OversizedChunk;
    }

    m_chunk_ids.push_back(id);
    for (const char ch : id.bytes) {
        m_payload.push_back(static_cast<u8>(ch));
    }
    psx::compat::AppendLe<u32>(m_payload, static_cast<u32>(data.size()));
    psx::compat::AppendLe<u32>(m_payload, chunk_version);
    m_payload.insert(m_payload.end(), data.begin(), data.end());
    return SnapshotError::Ok;
}

void WriteSnapshotHeader(u8* hdr, u32 flags, u64 vsync_count, u32 chunk_count, u32 crc) noexcept {
    psx::compat::MemoryCopy(hdr, kSnapshotMagic.data(), kSnapshotMagic.size());
    psx::compat::WriteInt<u32, false>(hdr + kHeaderVersionOffset, kSnapshotFormatVersion);
    psx::compat::WriteInt<u32, false>(hdr + kHeaderFlagsOffset, flags);
    psx::compat::WriteInt<u64, false>(hdr + kHeaderVsyncOffset, vsync_count);
    psx::compat::WriteInt<u32, false>(hdr + kHeaderChunkCountOffset, chunk_count);
    psx::compat::WriteInt<u32, false>(hdr + kHeaderCrcOffset, crc);
}

std::span<const u8> SnapshotWriter::FinishInPlace(bool skip_crc) {
    if (m_ext_storage.size() < kSnapshotHeaderSize || m_ext_used < kSnapshotHeaderSize) {
        return {};
    }
    const u32 crc =
        skip_crc ? 0U
                 : ComputePayloadCrc32({m_ext_storage.data() + kSnapshotHeaderSize, m_ext_used - kSnapshotHeaderSize});
    WriteSnapshotHeader(m_ext_storage.data(), m_flags, m_vsync_count, static_cast<u32>(m_chunk_ids.size()), crc);
    return {m_ext_storage.data(), m_ext_used};
}

void SnapshotWriter::FinishInto(std::vector<u8>& out, bool skip_crc) const {
    if (!m_ext_storage.empty() && m_ext_used >= kSnapshotHeaderSize) {
        out.resize(m_ext_used);
        psx::compat::MemoryCopy(out.data(), m_ext_storage.data(), m_ext_used);
        const u32 crc =
            skip_crc ? 0U : ComputePayloadCrc32({out.data() + kSnapshotHeaderSize, m_ext_used - kSnapshotHeaderSize});
        WriteSnapshotHeader(out.data(), m_flags, m_vsync_count, static_cast<u32>(m_chunk_ids.size()), crc);
        return;
    }
    const u32 crc = skip_crc ? 0U : ComputePayloadCrc32(m_payload);
    out.resize(kSnapshotHeaderSize + m_payload.size());
    WriteSnapshotHeader(out.data(), m_flags, m_vsync_count, static_cast<u32>(m_chunk_ids.size()), crc);
    if (!m_payload.empty()) {
        psx::compat::MemoryCopy(out.data() + kSnapshotHeaderSize, m_payload.data(), m_payload.size());
    }
}

std::vector<u8> SnapshotWriter::Finish(bool skip_crc) const {
    std::vector<u8> out;
    FinishInto(out, skip_crc);
    return out;
}

SnapshotError SnapshotReader::Open(std::span<const u8> bytes, SnapshotReader& out) {
    out = SnapshotReader{};

    SnapshotHeader header{};
    if (const SnapshotError err = ParseHeader(bytes, header); err != SnapshotError::Ok) {
        return err;
    }

    const auto payload = bytes.subspan(kSnapshotHeaderSize);
    if (header.chunk_count > payload.size() / kSnapshotChunkHeaderSize) {
        return SnapshotError::TruncatedChunk;
    }

    std::vector<SnapshotChunkView> chunks;
    chunks.reserve(header.chunk_count);
    usize offset = 0;
    for (u32 i = 0; i < header.chunk_count; ++i) {
        if (const SnapshotError err = ParseNextChunk(payload, offset, chunks); err != SnapshotError::Ok) {
            return err;
        }
    }
    if (offset != payload.size()) {
        return SnapshotError::TrailingData;
    }
    if (header.payload_crc32 != 0U && header.payload_crc32 != ComputePayloadCrc32(payload)) {
        return SnapshotError::InvalidPayload;
    }

    out.m_header = header;
    out.m_chunks = std::move(chunks);
    return SnapshotError::Ok;
}

std::optional<SnapshotChunkView> SnapshotReader::FindChunk(const ChunkID& id) const {
    for (const SnapshotChunkView& chunk : m_chunks) {
        if (chunk.id == id) {
            return chunk;
        }
    }
    return std::nullopt;
}

SnapshotArchive::SnapshotArchive(u64 vsync_count, u32 flags) {
    m_header.vsync_count = vsync_count;
    m_header.flags = flags;
}

SnapshotError SnapshotArchive::AddChunk(const ChunkID& id, std::span<const u8> data, u32 chunk_version) {
    if (m_chunks.size() >= kMaxSnapshotChunkCount) {
        return SnapshotError::TooManyChunks;
    }
    if (FindChunk(id) != nullptr) {
        return SnapshotError::DuplicateChunk;
    }
    if (data.size() > kMaxSnapshotChunkBytes) {
        return SnapshotError::OversizedChunk;
    }
    m_chunks.push_back(SnapshotChunk{
        .id = id,
        .version = chunk_version,
        .data = {data.begin(), data.end()},
    });
    m_header.chunk_count = static_cast<u32>(m_chunks.size());
    return SnapshotError::Ok;
}

const SnapshotChunk* SnapshotArchive::FindChunk(const ChunkID& id) const {
    for (const SnapshotChunk& chunk : m_chunks) {
        if (chunk.id == id) {
            return &chunk;
        }
    }
    return nullptr;
}

SnapshotError SnapshotArchive::Serialize(std::vector<u8>& out) const {
    out.clear();
    SnapshotWriter writer(m_header.vsync_count, m_header.flags);
    for (const SnapshotChunk& chunk : m_chunks) {
        if (const SnapshotError err = writer.AddChunk(chunk.id, chunk.data, chunk.version); err != SnapshotError::Ok) {
            return err;
        }
    }
    out = writer.Finish();
    return SnapshotError::Ok;
}

SnapshotError SnapshotArchive::Parse(std::span<const u8> bytes, SnapshotArchive& out) {
    out = SnapshotArchive{};
    SnapshotReader reader;
    if (const SnapshotError err = SnapshotReader::Open(bytes, reader); err != SnapshotError::Ok) {
        return err;
    }
    out.m_header = reader.Header();
    out.m_chunks.reserve(reader.Chunks().size());
    for (const SnapshotChunkView& view : reader.Chunks()) {
        out.m_chunks.push_back(SnapshotChunk{
            .id = view.id,
            .version = view.version,
            .data = {view.data.begin(), view.data.end()},
        });
    }
    return SnapshotError::Ok;
}

} // namespace psx
