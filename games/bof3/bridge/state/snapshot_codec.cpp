#include "games/bof3/bridge/state/snapshot_codec.hpp"

#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>

#include "compat/bus/address_space.h"
#include "compat/bus/arena.h"
#include "compat/bus/console.h"
#include "compat/cdrom/cd.h"
#include "compat/kernel/kernel.h"
#include "compat/kernel/psyq_ext.h"
#include "compat/kernel/vsync.h"
#include "compat/spu/audio.h"
#include "compat/spu/snd_snapshot.h"
#include "compat/state/snapshot.h"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/state/extended_state.hpp"
#include "games/bof3/bridge/state/native_runtime.hpp"
#include "games/bof3/disc_catalog.h"
#include "gpu/gpu_tag.h"
#include "gpu/video.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

extern "C" {
#include "engine/emi/loader/emi.h"
#include "engine/sys/boot/boot.h"

void ResumeGameLoop(void);
}

namespace bof3::bridge {
namespace {

using ::core::uptr;
using ::core::usize;

constexpr u32 kModuleStateMagic = 0x4244434Du; // "BDCM"
constexpr u32 kModuleStateVersion = 1u;
constexpr usize kModuleMetaBytes = 24u;

constexpr psx::ChunkID kChunkArenas = psx::MakeChunkID('A', 'R', 'E', 'N');
constexpr psx::ChunkID kChunkPrimArena = psx::MakeChunkID('P', 'A', 'R', 'N');
constexpr psx::ChunkID kChunkScene = psx::MakeChunkID('S', 'C', 'E', 'N');
constexpr psx::ChunkID kChunkExtended = psx::MakeChunkID('E', 'X', 'T', 'D');

struct RegionRange {
    uptr begin = 0u;
    uptr end = 0u;
    u32 index = 0u;
};

constexpr u8 kPtrNull = 0u;
constexpr u8 kPtrRegion = 1u;
constexpr u8 kPtrGuest = 2u;
constexpr u8 kPtrModuleDelta = 3u;
constexpr u8 kPtrPrimArena = 4u;
constexpr u8 kPtrGpuTerm = 5u;

[[nodiscard]] std::vector<RegionRange> BuildRegionRanges(std::span<const StateRegion> regions) {
    std::vector<RegionRange> ranges;
    ranges.reserve(regions.size());
    for (usize i = 0u; i < regions.size(); ++i) {
        const auto base = reinterpret_cast<uptr>(regions[i].ResolvedPtr());
        const usize sz = regions[i].ResolvedSize();
        if (base != 0u && sz > 0u) {
            ranges.push_back(RegionRange{.begin = base, .end = base + sz, .index = static_cast<u32>(i)});
        }
    }
    std::ranges::sort(ranges, {}, &RegionRange::begin);
    return ranges;
}

void EncodeHostPtr(const void* ptr, std::span<const RegionRange> ranges, std::vector<u8>& out) {
    if (ptr == nullptr) {
        out.push_back(kPtrNull);
        return;
    }
    const auto addr = reinterpret_cast<uptr>(ptr);
    const auto arena_begin = reinterpret_cast<uptr>(&g_GfxNativePrimArena[0][0]);
    constexpr usize kArenaBytes = sizeof(g_GfxNativePrimArena);
    if (addr >= arena_begin && (addr - arena_begin) < kArenaBytes) {
        out.push_back(kPtrPrimArena);
        ::core::AppendLe<u32>(out, static_cast<u32>(addr - arena_begin));
        return;
    }
    const auto it = std::ranges::upper_bound(ranges, addr, {}, &RegionRange::begin);
    if (it != ranges.begin()) {
        const RegionRange& range = *(it - 1);
        if (addr >= range.begin && addr < range.end) {
            out.push_back(kPtrRegion);
            ::core::AppendLe<u32>(out, range.index);
            ::core::AppendLe<u32>(out, static_cast<u32>(addr - range.begin));
            return;
        }
    }
    if (const u32 guest = psx::TryPackGuestAddress(ptr); guest != 0u) {
        out.push_back(kPtrGuest);
        ::core::AppendLe<u32>(out, guest);
        return;
    }
    const auto anchor = reinterpret_cast<uptr>(&SYS_Main);
    out.push_back(kPtrModuleDelta);
    ::core::AppendLe<u64>(out, static_cast<u64>(addr - anchor));
}

[[nodiscard]] bool DecodeHostPtr(::core::ByteReader& r, std::span<const StateRegion> regions, void*& out_ptr,
                                 bool& is_term) {
    is_term = false;
    const auto kind = r.Le<u8>();
    if (!kind) return false;
    switch (*kind) {
    case kPtrNull:
        out_ptr = nullptr;
        return true;
    case kPtrGpuTerm:
        out_ptr = nullptr;
        is_term = true;
        return true;
    case kPtrRegion: {
        const auto idx = r.Le<u32>();
        const auto off = r.Le<u32>();
        if (!idx || !off || *idx >= regions.size()) return false;
        const usize sz = regions[*idx].ResolvedSize();
        if (*off >= sz) return false;
        out_ptr = static_cast<u8*>(regions[*idx].ResolvedPtr()) + *off;
        return true;
    }
    case kPtrPrimArena: {
        const auto off = r.Le<u32>();
        if (!off || *off >= sizeof(g_GfxNativePrimArena)) return false;
        out_ptr = &g_GfxNativePrimArena[0][0] + *off;
        return true;
    }
    case kPtrGuest: {
        const auto guest = r.Le<u32>();
        if (!guest) return false;
        out_ptr = psx::ResolveGuestByte(*guest);
        return true;
    }
    case kPtrModuleDelta: {
        const auto delta = r.Le<u64>();
        if (!delta) return false;
        const auto anchor = reinterpret_cast<uptr>(&SYS_Main);
        out_ptr = reinterpret_cast<void*>(static_cast<uptr>(anchor + *delta));
        return true;
    }
    default:
        return false;
    }
}

void SerializeResidentState(std::vector<u8>& out) {
    out.clear();
    const auto regions = NativeStateRegions();
    const auto spans = NativePointerSpans();
    const auto ranges = BuildRegionRanges(regions);

    ::core::AppendLe<u32>(out, static_cast<u32>(regions.size()));
    ::core::AppendLe<u32>(out, static_cast<u32>(spans.size()));
    for (const StateRegion& reg : regions) {
        const usize sz = reg.ResolvedSize();
        ::core::AppendLe<u32>(out, static_cast<u32>(sz));
        if (sz > 0u) {
            const usize at = out.size();
            out.resize(at + sz);
            std::memcpy(out.data() + at, reg.ResolvedPtr(), sz);
        }
    }

    for (const StatePointerSpan& span : spans) {
        if (span.region_index >= regions.size()) continue;
        const auto* base = static_cast<const u8*>(regions[span.region_index].ResolvedPtr());
        for (u32 i = 0u; i < span.count; ++i) {
            const usize off = static_cast<usize>(span.base_offset) + (static_cast<usize>(i) * span.stride);
            if (span.gpu_tag) {
                u64 tag = 0u;
                std::memcpy(&tag, base + off, sizeof(tag));
                const u8 len = static_cast<u8>(tag >> psx::kGPULenShift);
                const u64 addr = tag & psx::kGPUTermAddr;
                out.push_back(len);
                if (addr == psx::kGPUTermAddr) {
                    out.push_back(kPtrGpuTerm);
                } else if (addr == 0u) {
                    out.push_back(kPtrNull);
                } else {
                    EncodeHostPtr(psx_ot_decode_addr(addr), ranges, out);
                }
            } else {
                uptr raw = 0u;
                std::memcpy(&raw, base + off, sizeof(raw));
                EncodeHostPtr(reinterpret_cast<const void*>(raw), ranges, out);
            }
        }
    }
}

[[nodiscard]] bool ProcessResidentState(std::span<const u8> in, bool apply) {
    const auto regions = NativeStateRegions();
    const auto spans = NativePointerSpans();
    ::core::ByteReader r(::core::ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
    const auto reg_count = r.Le<u32>();
    const auto span_count = r.Le<u32>();
    if (!reg_count || !span_count || *reg_count != regions.size() || *span_count != spans.size()) return false;

    for (const StateRegion& reg : regions) {
        const auto sz = r.Le<u32>();
        if (!sz || *sz != reg.ResolvedSize()) return false;
        const auto bytes = r.Take(*sz);
        if (!bytes) return false;
        if (apply && *sz > 0u) std::memcpy(reg.ResolvedPtr(), bytes->data(), *sz);
    }

    for (const StatePointerSpan& span : spans) {
        if (span.region_index >= regions.size()) continue;
        auto* base = static_cast<u8*>(regions[span.region_index].ResolvedPtr());
        for (u32 i = 0u; i < span.count; ++i) {
            const usize off = static_cast<usize>(span.base_offset) + (static_cast<usize>(i) * span.stride);
            void* target = nullptr;
            bool is_term = false;
            if (span.gpu_tag) {
                const auto len = r.Le<u8>();
                if (!len || !DecodeHostPtr(r, regions, target, is_term)) return false;
                if (apply) {
                    u64 encoded = 0u;
                    if (is_term)
                        encoded = psx::kGPUTermAddr;
                    else if (target)
                        encoded = psx_ot_encode_addr(reinterpret_cast<uptr>(target)) & psx::kGPUTermAddr;
                    const u64 tag = (static_cast<u64>(*len) << psx::kGPULenShift) | encoded;
                    std::memcpy(base + off, &tag, sizeof(tag));
                }
            } else {
                if (!DecodeHostPtr(r, regions, target, is_term)) return false;
                if (apply) {
                    const auto raw = reinterpret_cast<uptr>(target);
                    std::memcpy(base + off, &raw, sizeof(raw));
                }
            }
        }
    }
    return r.Remaining() == 0u;
}

[[nodiscard]] bool ValidateResidentState(std::span<const u8> in) {
    return ProcessResidentState(in, false);
}

[[nodiscard]] bool DeserializeResidentState(std::span<const u8> in) {
    return ProcessResidentState(in, true);
}

void SerializeOverlayImages(const OverlayRegistry& overlays, std::vector<u8>& out) {
    out.clear();
    const auto installed = overlays.Installed();
    ::core::AppendLe<u32>(out, static_cast<u32>(installed.size()));
    for (const usize idx : installed) {
        ::core::AppendLe<u32>(out, static_cast<u32>(idx));
    }
}

[[nodiscard]] bool ParseOverlayImageIndices(std::span<const u8> in, std::vector<u32>& out_indices) {
    out_indices.clear();
    const auto catalog = NativeProgramImages();
    ::core::ByteReader r(::core::ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
    const auto count = r.Le<u32>();
    if (!count || *count > catalog.size() || *count > (r.Remaining() / sizeof(u32))) return false;
    out_indices.reserve(*count);
    for (u32 i = 0u; i < *count; ++i) {
        const auto idx = r.Le<u32>();
        if (!idx || *idx >= catalog.size()) return false;
        out_indices.push_back(*idx);
    }
    return r.Remaining() == 0u;
}

void ApplyOverlayImageIndices(OverlayRegistry& overlays, std::span<const u32> indices) {
    const auto catalog = NativeProgramImages();
    overlays.ForgetAll();
    for (const u32 idx : indices) {
        overlays.Activate(catalog[idx]);
    }
}

void SerializeModuleMeta(u64 tick_count, std::vector<u8>& out) {
    out.clear();
    out.reserve(kModuleMetaBytes);
    ::core::AppendLe<u32>(out, psx::kSnapshotMetaVersion);
    ::core::AppendLe<u32>(out, static_cast<u32>(sizeof(void*)));
    ::core::AppendLe<u64>(out, ComputeModuleBuildFingerprint());
    ::core::AppendLe<u32>(out, static_cast<u32>(NativeProgramImages().size()));
    ::core::AppendLe<u32>(out, static_cast<u32>(tick_count));
}

[[nodiscard]] bool ValidateModuleMeta(std::span<const u8> in) {
    if (in.size() != kModuleMetaBytes) return false;
    ::core::ByteReader r(::core::ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
    const auto abi = r.Le<u32>();
    const auto ptr_w = r.Le<u32>();
    const auto fingerprint = r.Le<u64>();
    const auto img_count = r.Le<u32>();
    const auto frame = r.Le<u32>();
    if (!abi || !ptr_w || !fingerprint || !img_count || !frame || r.Remaining() != 0u) return false;
    return *abi == psx::kSnapshotMetaVersion && *ptr_w == static_cast<u32>(sizeof(void*)) &&
           *fingerprint == ComputeModuleBuildFingerprint() &&
           *img_count == static_cast<u32>(NativeProgramImages().size());
}

} // namespace

u64 ComputeModuleBuildFingerprint() {
    // Relative callback positions alone survive a uniform shift of the linked game code.
    const auto anchor = reinterpret_cast<uptr>(&SYS_Main);
    static const u64 image = psx::NativeImageLayout(anchor);
    u64 h = ::core::Fnv1a64MixU64(::core::kFnv1a64OffsetBasis, image);
    const auto regions = NativeStateRegions();
    const auto spans = NativePointerSpans();
    const auto images = NativeProgramImages();
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(regions.size()));
    for (const StateRegion& reg : regions) h = ::core::Fnv1a64MixU64(h, static_cast<u64>(reg.ResolvedSize()));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(spans.size()));
    for (const StatePointerSpan& sp : spans) {
        h = ::core::Fnv1a64MixU64(h, sp.region_index);
        h = ::core::Fnv1a64MixU64(h, sp.base_offset);
        h = ::core::Fnv1a64MixU64(h, sp.stride);
        h = ::core::Fnv1a64MixU64(h, sp.count);
        h = ::core::Fnv1a64MixU64(h, sp.gpu_tag ? 1u : 0u);
    }
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(images.size()));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(kDiscCatalog.size()));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(sizeof(g_GfxNativePrimArena)));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(reinterpret_cast<uptr>(&ResumeGameLoop) - anchor));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(reinterpret_cast<uptr>(&CD_OnReady) - anchor));
    h = ::core::Fnv1a64MixU64(h, static_cast<u64>(reinterpret_cast<uptr>(&CD_OnSync) - anchor));
    return h;
}

bool SaveDecompSnapshot(const ModuleSaveState& input, std::vector<byte>& out_bytes) {
    out_bytes.clear();
    std::vector<u8> raw;
    ::core::AppendLe<u32>(raw, kModuleStateMagic);
    ::core::AppendLe<u32>(raw, kModuleStateVersion);
    ::core::AppendLe<u64>(raw, input.tick_count);
    ::core::AppendLe<u32>(raw, input.vanilla ? 1u : 0u);

    psx::SnapshotWriter writer(input.tick_count, 0u);
    std::vector<u8> meta_snap;
    SerializeModuleMeta(input.tick_count, meta_snap);
    if (writer.AddChunk(psx::kChunkMeta, meta_snap) != psx::SnapshotError::Ok) return false;

    if (input.booted) {
        if (writer.AddChunk(psx::kChunkLowRam, psx::LowGuestRam()) != psx::SnapshotError::Ok) return false;
        if (writer.AddChunk(psx::kChunkScratch, input.scratchpad) != psx::SnapshotError::Ok) return false;
        std::vector<u8> arenas_snap;
        if (psx::ActiveArenas()->CaptureSnapshot(arenas_snap)) {
            if (writer.AddChunk(kChunkArenas, arenas_snap) != psx::SnapshotError::Ok) return false;
        }
        const std::span<const u8> prim_arena{&g_GfxNativePrimArena[0][0], sizeof(g_GfxNativePrimArena)};
        if (writer.AddChunk(kChunkPrimArena, prim_arena) != psx::SnapshotError::Ok) return false;
        if (input.overlays != nullptr) {
            std::vector<u8> imgs_snap;
            SerializeOverlayImages(*input.overlays, imgs_snap);
            if (writer.AddChunk(psx::kChunkImages, imgs_snap) != psx::SnapshotError::Ok) return false;
        }
        std::vector<u8> rbss_snap;
        SerializeResidentState(rbss_snap);
        if (writer.AddChunk(psx::kChunkResident, rbss_snap) != psx::SnapshotError::Ok) return false;
        const auto sites = psx::CurrentResumeSites();
        if (!sites.has_value()) {
            ENGINE_LOG_CH_WARN(::core::LogChannel::Game, "cannot save snapshot without audited coroutine resume sites");
            return false;
        }
        if (writer.AddChunk(psx::kChunkCoros, *sites) != psx::SnapshotError::Ok) return false;
        std::vector<u8> krnl_snap;
        if (!psx::CaptureVSyncSnapshot(krnl_snap)) return false;
        if (writer.AddChunk(psx::kChunkKernel, krnl_snap) != psx::SnapshotError::Ok) return false;
        if (input.video.capture_vram_gpu != nullptr) {
            std::vector<u8> vram_snap;
            std::vector<u8> gpu_snap;
            if (input.video.capture_vram_gpu(input.video.user_data, vram_snap, gpu_snap)) {
                if (writer.AddChunk(psx::kChunkVRAM, vram_snap) != psx::SnapshotError::Ok) return false;
                if (writer.AddChunk(psx::kChunkGPU, gpu_snap) != psx::SnapshotError::Ok) return false;
            }
        }
        if (input.video.capture_scene != nullptr) {
            std::vector<u8> scene_snap;
            input.video.capture_scene(input.video.user_data, scene_snap);
            if (!scene_snap.empty() && writer.AddChunk(kChunkScene, scene_snap) != psx::SnapshotError::Ok) {
                return false;
            }
        }
        std::vector<u8> gext_snap;
        if (psx::CaptureGPUGlobalsSnapshot(gext_snap)) {
            if (writer.AddChunk(psx::kChunkGPUExt, gext_snap) != psx::SnapshotError::Ok) return false;
        }
        std::vector<u8> owners_snap;
        psx::AppendSceneOwners(owners_snap);
        if (!owners_snap.empty() && writer.AddChunk(psx::kChunkSceneOwners, owners_snap) != psx::SnapshotError::Ok) {
            return false;
        }
        std::vector<u8> cd_snap;
        if (psx::CaptureCdSnapshot(cd_snap)) {
            if (writer.AddChunk(psx::kChunkCd, cd_snap) != psx::SnapshotError::Ok) return false;
        }
        if (psx::Console* console = psx::ActiveConsole()) {
            std::vector<u8> xa_snap;
            if (console->xa.CaptureSnapshot(xa_snap)) {
                if (writer.AddChunk(psx::kChunkXa, xa_snap) != psx::SnapshotError::Ok) return false;
            }
            std::vector<u8> mcrd_snap;
            if (!input.external_cards && console->memcards.CaptureSnapshot(mcrd_snap)) {
                if (writer.AddChunk(psx::kChunkMemCard, mcrd_snap) != psx::SnapshotError::Ok) return false;
            }
        }
        std::vector<u8> spu_snap;
        if (psx::CaptureSPUSnapshot(spu_snap)) {
            if (writer.AddChunk(psx::kChunkSPU, spu_snap) != psx::SnapshotError::Ok) return false;
        }
        std::vector<u8> snd_snap;
        if (psx::CaptureSndSnapshot(snd_snap)) {
            if (writer.AddChunk(psx::kChunkSnd, snd_snap) != psx::SnapshotError::Ok) return false;
        }
    }

    std::vector<u8> ext_snap;
    ActiveExtendedState().Serialize(ext_snap);
    if (writer.AddChunk(kChunkExtended, ext_snap) != psx::SnapshotError::Ok) return false;

    const std::vector<u8> snap_bytes = writer.Finish();
    ::core::AppendLe<u32>(raw, static_cast<u32>(snap_bytes.size()));
    const usize base = raw.size();
    raw.resize(base + snap_bytes.size());
    if (!snap_bytes.empty()) std::memcpy(raw.data() + base, snap_bytes.data(), snap_bytes.size());

    out_bytes.resize(raw.size());
    std::memcpy(out_bytes.data(), raw.data(), raw.size());
    return true;
}

namespace {

struct ValidatedSnapshotHeader {
    u64 ticks = 0u;
    bool vanilla = false;
    psx::SnapshotReader reader{};
    ExtendedState staged_ext{};
    bool has_staged_ext = false;
};

// Keep each optional device chunk paired with the bytes validated before committing the restore.
struct DeviceChunks {
    using Chunk = std::optional<psx::SnapshotChunkView>;
    Chunk vram, gpu, gpu_ext, cd, xa, memcard, spu, snd;

    [[nodiscard]] bool ValidateBuffers() const {
        if (vram.has_value() != gpu.has_value()) return false;
        if (vram && !psx::GPURegisters::Decode(vram->data, gpu->data)) return false;
        return (!spu || spu->data.size() == psx::SPU::SnapshotSize()) &&
               (!xa || psx::XaDecoder::ValidateSnapshot(xa->data)) &&
               (!memcard || psx::MemoryCards::ValidateSnapshot(memcard->data));
    }

    [[nodiscard]] bool ValidateCallbacks() const {
        return (!gpu_ext || psx::ValidateGPUGlobalsSnapshot(gpu_ext->data)) &&
               (!cd || psx::CdDrive::ValidateSnapshot(cd->data)) && (!snd || psx::ValidateSndSnapshot(snd->data));
    }

    [[nodiscard]] bool RestoreAudioAndStorage(bool external_cards) const {
        if (cd && !psx::RestoreCdSnapshot(cd->data)) return false;
        auto& console = *psx::ActiveConsole();
        if (xa && !console.xa.RestoreSnapshot(xa->data)) return false;
        if (!external_cards && memcard && !console.memcards.RestoreSnapshot(memcard->data)) return false;
        if (spu && !psx::RestoreSPUSnapshot(spu->data)) return false;
        if (snd && !psx::RestoreSndSnapshot(snd->data)) return false;
        psx::ClearStereoPcmRing();
        return true;
    }
};

struct StagedBootSnapshot {
    DeviceChunks devices{};
    psx::ResumeSites saved_sites{};
    std::span<const u8> kernel_chunk{};
    std::function<void()> commit_scene{};
    std::vector<u32> overlay_indices{};
    bool has_overlays = false;
    std::span<const u8> resident_chunk{};
    bool has_resident = false;
    std::span<const u8> scene_owners_chunk{};
    bool has_scene_owners = false;
};

[[nodiscard]] bool ValidateSnapshotHeader(std::span<const byte> bytes, ValidatedSnapshotHeader& out) {
    ::core::ByteReader r(::core::ByteSpan{bytes.data(), bytes.size()});
    const auto magic = r.Le<u32>();
    const auto version = r.Le<u32>();
    const auto ticks = r.Le<u64>();
    const auto vanilla = r.Le<u32>();
    const auto snap_size = r.Le<u32>();
    if (!magic || !version || !ticks || !vanilla || !snap_size) return false;
    if (*magic != kModuleStateMagic || *version != kModuleStateVersion) return false;
    const auto snap_span = r.Take(*snap_size);
    if (!snap_span || r.Remaining() != 0u) return false;

    const std::span<const u8> raw_snap{reinterpret_cast<const u8*>(snap_span->data()), snap_span->size()};
    if (psx::SnapshotReader::Open(raw_snap, out.reader) != psx::SnapshotError::Ok) return false;

    const auto meta = out.reader.FindChunk(psx::kChunkMeta);
    if (!meta.has_value() || !ValidateModuleMeta(meta->data)) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                            "snapshot build fingerprint mismatch; refusing load from a different game module build");
        return false;
    }

    // Validate EXTD into a local staging object before mutating any live state.
    if (const auto ext = out.reader.FindChunk(kChunkExtended); ext.has_value()) {
        if (!out.staged_ext.Deserialize(ext->data)) return false;
        out.has_staged_ext = true;
    }

    out.ticks = *ticks;
    out.vanilla = (*vanilla != 0u);
    return true;
}

[[nodiscard]] bool WithOptionalChunk(const psx::SnapshotReader& reader, psx::ChunkID id, auto operation) {
    const auto chunk = reader.FindChunk(id);
    return !chunk || operation(chunk->data);
}

[[nodiscard]] bool ValidateMachineBuffers(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx) {
    const auto fits = [&](psx::ChunkID id, usize size) {
        return WithOptionalChunk(reader, id, [size](std::span<const u8> data) { return data.size() == size; });
    };
    return fits(psx::kChunkLowRam, psx::LowGuestRam().size()) && fits(psx::kChunkScratch, ctx.scratchpad.size()) &&
           fits(kChunkArenas, psx::MemoryArenas::SnapshotSize()) && fits(kChunkPrimArena, sizeof(g_GfxNativePrimArena));
}

[[nodiscard]] bool StageResidentState(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx,
                                      StagedBootSnapshot& out) {
    if (ctx.overlays != nullptr) {
        if (const auto imgs = reader.FindChunk(psx::kChunkImages); imgs.has_value()) {
            if (!ParseOverlayImageIndices(imgs->data, out.overlay_indices)) return false;
            out.has_overlays = true;
        }
    }

    if (const auto rbss = reader.FindChunk(psx::kChunkResident); rbss.has_value()) {
        if (!ValidateResidentState(rbss->data)) return false;
        out.resident_chunk = rbss->data;
        out.has_resident = true;
    }
    return true;
}

[[nodiscard]] bool StageSceneState(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx,
                                   StagedBootSnapshot& out) {
    if (const auto owners = reader.FindChunk(psx::kChunkSceneOwners); owners.has_value()) {
        if (!psx::ValidateSceneOwners(owners->data)) return false;
        out.scene_owners_chunk = owners->data;
        out.has_scene_owners = true;
    }
    if (const auto scene = reader.FindChunk(kChunkScene); scene.has_value()) {
        if (ctx.video.stage_scene) out.commit_scene = ctx.video.stage_scene(ctx.video.user_data, scene->data);
        if (!out.commit_scene) {
            ENGINE_LOG_CH_ERROR(::core::LogChannel::Game, "snapshot scene rejected by the video backend");
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool StageBootSnapshot(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx,
                                     StagedBootSnapshot& out) {
    const auto coro = reader.FindChunk(psx::kChunkCoros);
    if (!coro.has_value() || coro->data.size() != sizeof(psx::ResumeSites)) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                            "snapshot missing coroutine resume sites; refusing unresumable load");
        return false;
    }
    std::memcpy(out.saved_sites.data(), coro->data.data(), out.saved_sites.size());
    if (!psx::ValidResumeSites(out.saved_sites) || !ValidateMachineBuffers(reader, ctx)) return false;
    out.devices = {.vram = reader.FindChunk(psx::kChunkVRAM),
                   .gpu = reader.FindChunk(psx::kChunkGPU),
                   .gpu_ext = reader.FindChunk(psx::kChunkGPUExt),
                   .cd = reader.FindChunk(psx::kChunkCd),
                   .xa = reader.FindChunk(psx::kChunkXa),
                   .memcard = reader.FindChunk(psx::kChunkMemCard),
                   .spu = reader.FindChunk(psx::kChunkSPU),
                   .snd = reader.FindChunk(psx::kChunkSnd)};
    if (!out.devices.ValidateBuffers()) return false;
    const auto kernel = reader.FindChunk(psx::kChunkKernel);
    if (!kernel) return false;
    out.kernel_chunk = kernel->data;

    return StageResidentState(reader, ctx, out) && StageSceneState(reader, ctx, out);
}

[[nodiscard]] bool WarmupCoroutineResumeSite(const psx::ResumeSites& saved_sites, const ModuleLoadTarget& ctx) {
    if (psx::CanResume(saved_sites, &ResumeGameLoop)) return true;

    // Silently run SYS_Main until thread 0 reaches kMainResumeSite with runtime_initialized=true.
    const bool prev_fast = psx::IsFastCdLoadEnabled();
    const bool prev_skip = ctx.skip_logo_movie != nullptr ? *ctx.skip_logo_movie : false;
    if (ctx.skip_logo_movie != nullptr) *ctx.skip_logo_movie = true;
    psx::SetFastCdLoad(true);

    constexpr u32 kMaxWarmupSteps = 2400u;
    for (u32 step = 0u; step < kMaxWarmupSteps && *ctx.booted && !psx::CanResume(saved_sites, &ResumeGameLoop);
         ++step) {
        if (psx::PendingVBlanks() == 0) *ctx.booted = psx::ResumeGame();
        psx::DeliverCdSectors();
        psx::RunKernelVBlank();
        psx::ConsumeOneVBlank();
    }

    psx::SetFastCdLoad(prev_fast);
    if (ctx.skip_logo_movie != nullptr) *ctx.skip_logo_movie = prev_skip;
    if (!*ctx.booted || !psx::CanResume(saved_sites, &ResumeGameLoop)) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                            "snapshot warmup failed to reach compatible coroutine resume site");
        return false;
    }
    return true;
}

[[nodiscard]] bool RestoreRamAndRegisters(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx,
                                          const StagedBootSnapshot& staged) {
    if (!WarmupCoroutineResumeSite(staged.saved_sites, ctx)) return false;

    // Warmup registers the native callbacks. Resolve them before overwriting live machine state.
    if (!psx::ValidateVSyncSnapshot(staged.kernel_chunk) || !staged.devices.ValidateCallbacks()) return false;

    const auto arenas = reader.FindChunk(kChunkArenas);
    if (arenas && psx::ActiveArenas()->HasBorrows()) return false;
    if (!WithOptionalChunk(reader, psx::kChunkLowRam, psx::RestoreLowGuestRam)) return false;
    if (const auto sp = reader.FindChunk(psx::kChunkScratch); sp && !sp->data.empty()) {
        std::memcpy(ctx.scratchpad.data(), sp->data.data(), sp->data.size());
    }
    if (arenas && !psx::ActiveArenas()->RestoreSnapshot(arenas->data)) return false;
    if (staged.has_overlays && ctx.overlays != nullptr) {
        ApplyOverlayImageIndices(*ctx.overlays, staged.overlay_indices);
    }
    return psx::RestoreVSyncSnapshot(staged.kernel_chunk);
}

[[nodiscard]] bool RelocateAreaCellPrims(const psx::SnapshotReader& reader, const StagedBootSnapshot& staged) {
    if (const auto prim_arena = reader.FindChunk(kChunkPrimArena); prim_arena.has_value()) {
        std::memcpy(&g_GfxNativePrimArena[0][0], prim_arena->data.data(), prim_arena->data.size());
    }
    if (staged.has_resident) {
        if (!DeserializeResidentState(staged.resident_chunk)) return false;
        ResetRestoredOrderingTables();
    }
    return true;
}

[[nodiscard]] bool RestoreAudioAndVideoState(const ModuleLoadTarget& ctx, const StagedBootSnapshot& staged) {
    const auto& devices = staged.devices;
    if (ctx.video.restore_vram_gpu != nullptr && devices.vram && devices.gpu) {
        if (!ctx.video.restore_vram_gpu(ctx.video.user_data, devices.vram->data, devices.gpu->data)) return false;
    }
    if (devices.gpu_ext && !psx::RestoreGPUGlobalsSnapshot(devices.gpu_ext->data)) return false;
    if (staged.has_scene_owners) psx::RestoreSceneOwners(staged.scene_owners_chunk);
    return devices.RestoreAudioAndStorage(ctx.external_cards);
}

[[nodiscard]] bool RestoreRunningGame(const psx::SnapshotReader& reader, const ModuleLoadTarget& ctx) {
    StagedBootSnapshot staged{};
    if (!StageBootSnapshot(reader, ctx, staged)) return false;
    if (!RestoreRamAndRegisters(reader, ctx, staged)) return false;
    if (!RelocateAreaCellPrims(reader, staged)) return false;
    if (!RestoreAudioAndVideoState(ctx, staged)) return false;

    if (!psx::RestoreWorkers(staged.saved_sites, &ResumeGameLoop)) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game, "snapshot worker restore failed");
        return false;
    }
    if (ctx.overlays != nullptr) ctx.overlays->NotifyAfterRestore();
    if (staged.commit_scene) staged.commit_scene();
    RebuildRestoredScenePackets();
    return true;
}

} // namespace

bool LoadDecompSnapshot(std::span<const byte> bytes, const ModuleLoadTarget& ctx) {
    ValidatedSnapshotHeader header{};
    if (!ValidateSnapshotHeader(bytes, header)) return false;

    const bool running = ctx.booted != nullptr && *ctx.booted;
    if (!running && (header.reader.FindChunk(psx::kChunkCoros) || header.reader.FindChunk(psx::kChunkLowRam))) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game, "campaign snapshot requires a running game");
        return false;
    }
    if (running && !RestoreRunningGame(header.reader, ctx)) return false;

    if (header.has_staged_ext) ActiveExtendedState() = std::move(header.staged_ext);
    if (ctx.out_tick_count != nullptr) *ctx.out_tick_count = header.ticks;
    if (ctx.out_vanilla != nullptr) *ctx.out_vanilla = header.vanilla;
    return true;
}

} // namespace bof3::bridge
