#include "games/bof3/bridge/decomp_module_host.hpp"

#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/log/log.hpp>
#include <engine/sim/luau_host.hpp>

#include "compat/bus/address_space.h"
#include "compat/bus/arena.h"
#include "compat/bus/console.h"
#include "compat/cdrom/cd.h"
#include "compat/cdrom/disc.h"
#include "compat/cdrom/movie.h"
#include "compat/kernel/kernel.h"
#include "compat/kernel/psyq_ext.h"
#include "compat/kernel/vsync.h"
#include "compat/pad/pad_bits.h"
#include "compat/spu/audio.h"
#include "compat/spu/snd_snapshot.h"
#include "compat/state/snapshot.h"
#include "games/bof3/bridge/emi_bridge.hpp"
#include "games/bof3/bridge/extended_state.hpp"
#include "games/bof3/bridge/field_scene_bridge.hpp"
#include "games/bof3/bridge/hook_bridge.hpp"
#include "games/bof3/bridge/mod_hook_bridge.hpp"
#include "games/bof3/bridge/openbof_video_bridge.hpp"
#include "games/bof3/bridge/port.h"
#include "games/bof3/bridge/text_i18n_bridge.hpp"
#include "games/bof3/disc_catalog.h"
#include "games/bof3/mod_hook_table.h"
#include "gpu/gpu_tag.h"
#include "gpu/video.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <optional>
#include <span>

extern "C" {
extern const u32 g_EmiSlotLbas[];
void CD_OnReady(unsigned char status, unsigned char* result);
void CD_OnSync(int status, unsigned char* result);
void (*BootDrawSyncCallback())();
i32 (*BootExceptionHandler())();
void (*XaSyncCallback())(unsigned char, unsigned char*);
void SYS_Main(void);
i32 ResumeGameLoop(void);
int IsTitleLoad(u8 site);
}

namespace bof3::bridge {
namespace {

constexpr StrView kExeImageName = "exe/slus_004_22";
constexpr usize kScratchpadSlack = 64u;
constexpr usize kMaxVfsReadBytes = 32u * 1024u * 1024u;
constexpr usize kMaxModScriptBytes = 4u * 1024u * 1024u;
constexpr u32 kModuleStateMagic = 0x4244434Du; // "BDCM"
constexpr u32 kModuleStateVersion = 1u;

constexpr psx::ChunkID kChunkArenas = psx::MakeChunkID('A', 'R', 'E', 'N');
constexpr psx::ChunkID kChunkPrimArena = psx::MakeChunkID('P', 'A', 'R', 'N');
constexpr psx::ChunkID kChunkScene = psx::MakeChunkID('S', 'C', 'E', 'N');
constexpr psx::ChunkID kChunkExtended = psx::MakeChunkID('E', 'X', 'T', 'D');

struct RegionRange {
    ::core::uptr begin = 0u;
    ::core::uptr end = 0u;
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
        const auto base = reinterpret_cast<::core::uptr>(regions[i].ResolvedPtr());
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
    const auto addr = reinterpret_cast<::core::uptr>(ptr);
    const auto arena_begin = reinterpret_cast<::core::uptr>(&g_GfxNativePrimArena[0][0]);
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
    const auto anchor = reinterpret_cast<::core::uptr>(&SYS_Main);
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
        const auto anchor = reinterpret_cast<::core::uptr>(&SYS_Main);
        out_ptr = reinterpret_cast<void*>(static_cast<::core::uptr>(anchor + *delta));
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
                ::core::uptr raw = 0u;
                std::memcpy(&raw, base + off, sizeof(raw));
                EncodeHostPtr(reinterpret_cast<const void*>(raw), ranges, out);
            }
        }
    }
}

[[nodiscard]] bool DeserializeResidentState(std::span<const u8> in) {
    const auto regions = NativeStateRegions();
    const auto spans = NativePointerSpans();
    ::core::ByteReader r(ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
    const auto reg_count = r.Le<u32>();
    const auto span_count = r.Le<u32>();
    if (!reg_count || !span_count || *reg_count != regions.size() || *span_count != spans.size()) return false;

    for (const StateRegion& reg : regions) {
        const auto sz = r.Le<u32>();
        if (!sz || *sz != reg.ResolvedSize()) return false;
        const auto bytes = r.Take(*sz);
        if (!bytes) return false;
        if (*sz > 0u) std::memcpy(reg.ResolvedPtr(), bytes->data(), *sz);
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
                const u64 encoded =
                    is_term ? psx::kGPUTermAddr
                            : (target == nullptr
                                   ? 0u
                                   : (psx_ot_encode_addr(reinterpret_cast<::core::uptr>(target)) & psx::kGPUTermAddr));
                const u64 tag = (static_cast<u64>(*len) << psx::kGPULenShift) | encoded;
                std::memcpy(base + off, &tag, sizeof(tag));
            } else {
                if (!DecodeHostPtr(r, regions, target, is_term)) return false;
                const auto raw = reinterpret_cast<::core::uptr>(target);
                std::memcpy(base + off, &raw, sizeof(raw));
            }
        }
    }
    return r.Remaining() == 0u;
}

void SerializeOverlayImages(const OverlayRegistry& overlays, std::vector<u8>& out) {
    out.clear();
    const auto installed = overlays.Installed();
    ::core::AppendLe<u32>(out, static_cast<u32>(installed.size()));
    for (const usize idx : installed) {
        ::core::AppendLe<u32>(out, static_cast<u32>(idx));
    }
}

[[nodiscard]] bool DeserializeOverlayImages(OverlayRegistry& overlays, std::span<const u8> in) {
    const auto catalog = NativeProgramImages();
    ::core::ByteReader r(ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
    const auto count = r.Le<u32>();
    if (!count) return false;
    std::vector<u32> indices;
    indices.reserve(*count);
    for (u32 i = 0u; i < *count; ++i) {
        const auto idx = r.Le<u32>();
        if (!idx || *idx >= catalog.size()) return false;
        indices.push_back(*idx);
    }
    if (r.Remaining() != 0u) return false;
    overlays.ForgetAll();
    for (const u32 idx : indices) {
        overlays.Activate(catalog[idx]);
    }
    return true;
}

constexpr usize kModuleMetaBytes = 24u;

void HashU64(u64& h, u64 value) noexcept {
    constexpr u64 kPrime = 1099511628211ull;
    for (u32 b = 0u; b < 8u; ++b) {
        h ^= (value >> (b * 8u)) & 0xFFull;
        h *= kPrime;
    }
}

[[nodiscard]] u64 ComputeModuleBuildFingerprint() {
    u64 h = 14695981039346656037ull;
    const auto regions = NativeStateRegions();
    const auto spans = NativePointerSpans();
    const auto images = NativeProgramImages();
    HashU64(h, static_cast<u64>(regions.size()));
    for (const StateRegion& reg : regions) HashU64(h, static_cast<u64>(reg.ResolvedSize()));
    HashU64(h, static_cast<u64>(spans.size()));
    for (const StatePointerSpan& sp : spans) {
        HashU64(h, sp.region_index);
        HashU64(h, sp.base_offset);
        HashU64(h, sp.stride);
        HashU64(h, sp.count);
        HashU64(h, sp.gpu_tag ? 1u : 0u);
    }
    HashU64(h, static_cast<u64>(images.size()));
    HashU64(h, static_cast<u64>(kDiscCatalog.size()));
    HashU64(h, static_cast<u64>(sizeof(g_GfxNativePrimArena)));
    const auto anchor = reinterpret_cast<::core::uptr>(&SYS_Main);
    HashU64(h, static_cast<u64>(reinterpret_cast<::core::uptr>(&ResumeGameLoop) - anchor));
    HashU64(h, static_cast<u64>(reinterpret_cast<::core::uptr>(&CD_OnReady) - anchor));
    HashU64(h, static_cast<u64>(reinterpret_cast<::core::uptr>(&CD_OnSync) - anchor));
    return h;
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
    ::core::ByteReader r(ByteSpan{reinterpret_cast<const byte*>(in.data()), in.size()});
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

void TrimLine(StrView& s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1u);
    }
    while (!s.empty() && s.back() == '/') s.remove_suffix(1u);
}

DecompGameHost* s_active_host = nullptr;

[[nodiscard]] bool WriteJsonReply(StrView text, char* out_buf, usize capacity, usize* out_size) noexcept {
    if (out_size != nullptr) *out_size = text.size();
    if (out_buf == nullptr || capacity == 0u) return false;
    const usize n = std::min(text.size(), capacity - 1u);
    if (n > 0u) std::memcpy(out_buf, text.data(), n);
    out_buf[n] = '\0';
    return text.size() < capacity;
}

[[nodiscard]] bool ReadVfsFile(const sdk::HostServiceTable* services, StrView path, usize max_bytes,
                               std::vector<u8>& out) {
    out.clear();
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return false;
    }
    const Str path_str{path};
    sdk::FileStat info{};
    if (!services->vfs->stat_file(services->host, path_str.c_str(), &info)) return false;
    if (!info.exists || info.is_directory || info.size == 0u || info.size > max_bytes) return false;
    out.resize(static_cast<usize>(info.size));
    usize read_size = 0u;
    if (!services->vfs->read_file(services->host, path_str.c_str(), out.data(), out.size(), &read_size)) {
        out.clear();
        return false;
    }
    out.resize(read_size);
    return !out.empty();
}

// VFS-backed IDiscFileSystem enabling HTTP --disc-url range streaming and local extracted trees.
class VfsDiscFileSystem final : public psx::IDiscFileSystem {
public:
    VfsDiscFileSystem(const sdk::HostServiceTable* services, Str prefix) noexcept
        : m_services(services), m_prefix(std::move(prefix)) {}

    [[nodiscard]] std::vector<psx::DiscFileEntry> Files() const override {
        std::vector<psx::DiscFileEntry> out;
        out.reserve(kDiscCatalog.size());
        for (const auto& entry : kDiscCatalog) {
            out.push_back(psx::DiscFileEntry{.path = Str{entry.path}, .size = entry.size});
        }
        return out;
    }

    usize ReadAt(StrView path, u64 offset, std::span<u8> out) override {
        if (!sdk::SupportsVFS(m_services) || out.empty()) return 0u;
        const Str vfs_path = MakePath(path);
        if (sdk::SupportsVfsReadRange(m_services)) {
            usize got = 0u;
            if (!m_services->vfs->read_range(m_services->host, vfs_path.c_str(), offset, out.data(), out.size(),
                                             &got)) {
                return 0u;
            }
            return got;
        }
        std::vector<u8> file_bytes;
        if (!ReadVfsFile(m_services, vfs_path, kMaxVfsReadBytes, file_bytes)) return 0u;
        if (offset >= file_bytes.size()) return 0u;
        const usize avail = file_bytes.size() - static_cast<usize>(offset);
        const usize count = std::min(avail, out.size());
        std::memcpy(out.data(), file_bytes.data() + static_cast<usize>(offset), count);
        return count;
    }

    [[nodiscard]] Str Describe() const override { return "vfs:" + m_prefix; }

private:
    [[nodiscard]] Str MakePath(StrView rel) const {
        if (m_prefix.empty()) return Str{rel};
        Str full = m_prefix;
        if (!full.ends_with('/')) full.push_back('/');
        full.append(rel);
        return full;
    }

    const sdk::HostServiceTable* m_services = nullptr;
    Str m_prefix{};
};

void RegisterBootCallbacks() {
    psx::RegisterAllowedDrawSyncCallback(BootDrawSyncCallback());
    psx::EventKernel::RegisterAllowedEventHandler(BootExceptionHandler());
    psx::CdDrive::RegisterAllowedCallback(&CD_OnReady);
    psx::CdDrive::RegisterAllowedCallback(
        reinterpret_cast<psx::CdDrive::CallbackFn>(reinterpret_cast<void (*)()>(&CD_OnSync)));
    psx::CdDrive::RegisterAllowedCallback(XaSyncCallback());
}

void OnDecompFrameBoundary() {
    if (s_active_host != nullptr && s_active_host->IsBooted()) {
        // Hook point executed once per completed main loop frame boundary.
    }
}

bool OnDecompPlayLogoMovie() {
    return s_active_host != nullptr && s_active_host->PlayLogoMovie();
}

void OnDecompSetResumeSite(u8 site) {
    psx::SetResumeSite(site);
}

u16 MapInputMaskToPsxWireMask(u32 held_mask) noexcept {
    u16 wire = 0u;
    if ((held_mask & sdk::kInputUp) != 0u) wire |= psx::detail::kUp;
    if ((held_mask & sdk::kInputDown) != 0u) wire |= psx::detail::kDown;
    if ((held_mask & sdk::kInputLeft) != 0u) wire |= psx::detail::kLeft;
    if ((held_mask & sdk::kInputRight) != 0u) wire |= psx::detail::kRight;
    if ((held_mask & sdk::kInputConfirm) != 0u) wire |= psx::detail::kCross;
    if ((held_mask & sdk::kInputCancel) != 0u) wire |= psx::detail::kCircle;
    if ((held_mask & sdk::kInputMenu) != 0u) wire |= psx::detail::kStart;
    if ((held_mask & sdk::kInputAuxWest) != 0u) wire |= psx::detail::kSquare;
    if ((held_mask & sdk::kInputAuxNorth) != 0u) wire |= psx::detail::kTriangle;
    if ((held_mask & sdk::kInputPrevious) != 0u) wire |= psx::detail::kL1;
    if ((held_mask & sdk::kInputNext) != 0u) wire |= psx::detail::kR1;
    if ((held_mask & sdk::kInputLeftTrigger) != 0u) wire |= psx::detail::kL2;
    if ((held_mask & sdk::kInputRightTrigger) != 0u) wire |= psx::detail::kR2;
    if ((held_mask & sdk::kInputSelect) != 0u) wire |= psx::detail::kSelect;
    if ((held_mask & sdk::kInputLeftStick) != 0u) wire |= psx::detail::kL3;
    if ((held_mask & sdk::kInputRightStick) != 0u) wire |= psx::detail::kR3;
    return wire;
}

bool DevReloadModsThunk(void* user_data) {
    auto* host = static_cast<DecompGameHost*>(user_data);
    return host != nullptr && host->ReloadMods(nullptr, nullptr, 0u);
}

void DevSetVanillaThunk(void* user_data, bool vanilla) {
    if (auto* host = static_cast<DecompGameHost*>(user_data); host != nullptr) {
        host->SetVanillaMode(vanilla);
    }
}

bool DevSetLangThunk(void* user_data, StrView bcp47) {
    auto* host = static_cast<DecompGameHost*>(user_data);
    return host != nullptr && host->SetLocaleTag(bcp47);
}

struct InstanceSlot {
    std::optional<DecompGameHost> host{};
};

InstanceSlot* Slot(const sdk::HostServiceTable* services) noexcept {
    if (!sdk::SupportsPlay(services)) return nullptr;
    return static_cast<InstanceSlot*>(
        services->instance_storage(services->host, sizeof(InstanceSlot), alignof(InstanceSlot)));
}

bool ModuleLoad(const sdk::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (!slot->host.has_value()) slot->host.emplace();
    return slot->host->Load(services, is_reload);
}

void ModuleQuiesce(const sdk::HostServiceTable* services, bool is_reload) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const sdk::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return;
    slot->host->Shutdown(services, is_reload);
    slot->host.reset();
}

void ModuleTick(const sdk::HostServiceTable* services, f64 dt) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->Tick(services, dt);
    }
}

void ModuleRenderExtract(const sdk::HostServiceTable* services, f64 alpha) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->host.has_value()) {
        slot->host->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const sdk::HostServiceTable* services, const sdk::StateWriter* writer) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value() || writer == nullptr || writer->write == nullptr) return false;
    std::vector<byte> bytes;
    if (!slot->host->SaveModuleState(bytes)) return false;
    return writer->write(writer->ctx, kDecompStateSchemaVersion, bytes.data(), bytes.size());
}

bool ModuleDeserialize(const sdk::HostServiceTable* services, const sdk::StateView* state) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value() || state == nullptr ||
        state->schema_version != kDecompStateSchemaVersion) {
        return false;
    }
    return slot->host->LoadModuleState(ByteSpan{reinterpret_cast<const byte*>(state->data), state->size});
}

bool ModuleReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    return slot->host->ReloadMods(services, mod_paths, mod_count);
}

bool ModuleQueryDomainJson(const sdk::HostServiceTable* services, sdk::StrView domain_name, char* out_json,
                           usize capacity, usize* out_size) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    const StrView domain = domain_name.utf8 != nullptr ? StrView{domain_name.utf8, domain_name.size} : StrView{};
    return slot->host->QueryDomainJson(domain, out_json, capacity, out_size);
}

bool ModuleExecDevCommand(const sdk::HostServiceTable* services, sdk::StrView command_line, char* out_reply,
                          usize capacity, usize* out_size) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->host.has_value()) return false;
    const StrView cmd = command_line.utf8 != nullptr ? StrView{command_line.utf8, command_line.size} : StrView{};
    return slot->host->ExecuteCommand(cmd, out_reply, capacity, out_size);
}

const sdk::GameModuleContract kDecompModuleApi{
    sdk::kContractABIVersion,
    static_cast<u32>(sizeof(sdk::GameModuleContract)),
    kDecompStateSchemaVersion,
    sdk::kModuleFlagHotReloadable | sdk::kModuleFlagStateHandover | sdk::kModuleFlagRenderExtract,
    "bof3",
    "1.4.0",
    &ModuleLoad,
    &ModuleQuiesce,
    &ModuleUnload,
    &ModuleTick,
    &ModuleRenderExtract,
    &ModuleSerialize,
    &ModuleDeserialize,
    &ModuleReloadMods,
    &ModuleQueryDomainJson,
    &ModuleExecDevCommand,
};

} // namespace

DecompGameHost::DecompGameHost() {
    m_psx_arenas.resize(psx::kArenaTotalBytes, 0u);
    m_psx_scratchpad.resize(psx::kArenaScratchpadBytes + kScratchpadSlack, 0u);
    m_pad_buf.fill(static_cast<char>(0xFFu));
    m_pad_buf[0] = 0x00;
    m_pad_buf[1] = 0x41;
}

DecompGameHost::~DecompGameHost() {
    Shutdown(m_services, false);
}

const sdk::GameModuleContract* DecompGameHost::GetModuleApi() noexcept {
    return &kDecompModuleApi;
}

bool DecompGameHost::Init(const sdk::HostServiceTable* services) {
    m_services = services;
    if (!m_rules_registered) {
        bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
        m_rules_registered = true;
    }

    s_active_host = this;
    HookSystem::SetLifecycleCallbacks({
        .play_logo_movie = &OnDecompPlayLogoMovie,
        .on_frame_boundary = &OnDecompFrameBoundary,
        .set_resume_site = &OnDecompSetResumeSite,
        .begin_field_decal = &FieldSceneBeginDecal,
        .begin_field_model = &FieldSceneBeginModel,
        .begin_field_sprite = &FieldSceneBeginSprite,
        .end_field_draw = &FieldSceneEndDraw,
        .ui_panel_begin = &FieldSceneUIPanelBegin,
        .ui_panel_end = &FieldSceneUIPanelEnd,
    });

    m_ui_bridge.Attach(&m_i18n, m_vanilla);
    ActiveTextI18nBridge().Attach(&m_i18n, m_vanilla);
    m_dev_bridge.SetCallbacks({
        .user_data = this,
        .reload_mods = &DevReloadModsThunk,
        .set_vanilla = &DevSetVanillaThunk,
        .set_lang = &DevSetLangThunk,
    });

    if (!m_video) {
        m_video = std::make_unique<VideoBridge>();
    }
    psx::SetActiveVideo(m_video.get());
    m_video->ConfigureWidescreen(m_viewport_w, m_viewport_h, m_vanilla);

    if (!m_luau) {
        m_luau = std::make_unique<sim::LuauHost>(m_runtime);
    }
    BindModHost({
        .luau = m_luau.get(),
        .rules = &m_runtime.Rules(),
        .frame_arena = nullptr,
        .vanilla = m_vanilla,
    });
    RegisterBof3GameLuauApi(*m_luau);

    m_initialized = true;
    return true;
}

bool DecompGameHost::MountDiscFromVfs(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr) return false;

    sdk::FileStat exe_stat{};
    if (services->vfs->stat_file(services->host, "disc/SLUS_004.22", &exe_stat) && exe_stat.exists) {
        m_disc = psx::OpenFileDisc(std::make_unique<VfsDiscFileSystem>(services, "disc"), "SLUS_004.22",
                                   psx::DiscCatalog{"SLUS-00422", kDiscCatalog});
        return m_disc != nullptr;
    }
    if (services->vfs->stat_file(services->host, "SLUS_004.22", &exe_stat) && exe_stat.exists) {
        m_disc = psx::OpenFileDisc(std::make_unique<VfsDiscFileSystem>(services, ""), "SLUS_004.22",
                                   psx::DiscCatalog{"SLUS-00422", kDiscCatalog});
        return m_disc != nullptr;
    }
    return false;
}

bool DecompGameHost::BootDecompRuntime() {
    if (!m_disc) return false;
    if (!psx::TryBindDefaultArenas(m_psx_arenas, m_psx_scratchpad) || !psx::ActiveArenas()->TryReset()) {
        return false;
    }

    HookSystem::ClearToggles(HookToggleDomain::Fix);
    HookSystem::ClearToggles(HookToggleDomain::Feature);
    HookSystem::ClearFuncs();
    HookSystem::ResetAll();
    ApplyModToggles();

    if (psx::Console* console = psx::ActiveConsole()) {
        console->events.Reset();
        console->xa.Reset();
    }
    if (m_video) m_video->HardReset();
    psx::ResetGPUGlobals();
    psx::ClearGPUTagHostFallback();
    psx::ResetStubs();
    psx::SetPalVideoMode(false);

    std::ranges::fill(m_psx_scratchpad, 0u);
    psx::ResetGuestRam();
    psx::SeedKernelRam();
    psx::ClearResidentRegions();
    RegisterBootCallbacks();
    const auto state_regions = NativeStateRegions();
    psx::SetStaticImageAnchor(state_regions.empty() ? nullptr : state_regions.front().ResolvedPtr());
    for (const StateRegion& region : state_regions) {
        psx::RegisterResidentRegion(static_cast<u8*>(region.ResolvedPtr()), region.ResolvedSize());
    }
    NativeResetAll();
    psx::InitSPU();
    psx::SetSndSnapshotHooks(&Psx_SndSnapshotSize, &Psx_SndCaptureSnapshot, &Psx_SndValidateSnapshot,
                             &Psx_SndRestoreSnapshot);
    psx::ResetAudioClock();

    m_overlays.Init(NativeProgramImages(), NativeSlotHooks());
    InstallFieldSceneHooks();
    const EmiLoaderBindings bindings{
        .exe_image_name = kExeImageName.data(),
        .slot_lbas = g_EmiSlotLbas,
        .slot_count = kDiscCatalog.size(),
        .step = NativeEmiStepPtr(),
        .on_transfer = nullptr,
    };
    if (!InstallEmiLoader(m_overlays, *m_disc, bindings)) return false;

    psx::AttachDisc(*m_disc);
    if (const auto exe = m_disc->TimingExtent("SLUS_004.22")) {
        const u32 secs = (exe->size + psx::kSectorSize - 1u) / psx::kSectorSize;
        if (psx::Console* console = psx::ActiveConsole()) console->cd.SetHeadLba(exe->lba + secs);
    }
    m_booted = psx::StartGame(&SYS_Main);
    psx::ResetVSyncState();
    if (m_booted) {
        ActiveLifecycleRegistry().Dispatch(LifecycleEvent::GameLoaded);
    }
    return m_booted;
}

void DecompGameHost::LoadLocaleTomlsFromVfs(const sdk::HostServiceTable* services) {
    if (m_vanilla || !sdk::SupportsVFS(services)) return;
    std::vector<u8> buf;
    const Str locale_path = std::format("i18n/{}.toml", m_active_locale);
    if (ReadVfsFile(services, locale_path, kMaxVfsReadBytes, buf)) {
        const StrView text{reinterpret_cast<const char*>(buf.data()), buf.size()};
        (void)m_i18n.ApplyLocalToml(text);
    }
}

void DecompGameHost::BootstrapModsFromVfs(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths,
                                          usize mod_count) {
    if (m_vanilla || services == nullptr || !sdk::SupportsVFS(services) || !m_luau) return;

    std::vector<Str> entries;
    if (mod_paths != nullptr && mod_count > 0u) {
        entries.reserve(mod_count);
        for (usize i = 0u; i < mod_count; ++i) {
            if (mod_paths[i].utf8 == nullptr || mod_paths[i].size == 0u) continue;
            StrView view{mod_paths[i].utf8, mod_paths[i].size};
            TrimLine(view);
            if (!view.empty()) entries.emplace_back(view);
        }
    } else {
        std::vector<u8> order_buf;
        if (ReadVfsFile(services, "mods/.pack_order", kMaxModScriptBytes, order_buf)) {
            StrView text{reinterpret_cast<const char*>(order_buf.data()), order_buf.size()};
            while (!text.empty()) {
                const usize nl = text.find('\n');
                StrView line = nl == StrView::npos ? text : text.substr(0u, nl);
                text = nl == StrView::npos ? StrView{} : text.substr(nl + 1u);
                TrimLine(line);
                if (!line.empty()) entries.emplace_back(line);
            }
        }
    }

    auto eval_script = [&](StrView chunk_id, StrView script_path) {
        std::vector<u8> buf;
        if (!ReadVfsFile(services, script_path, kMaxModScriptBytes, buf)) return;
        const StrView source{reinterpret_cast<const char*>(buf.data()), buf.size()};
        const auto res = m_luau->EvalModChunk(chunk_id, script_path, source);
        if (!res) {
            ENGINE_LOG_CH_WARN(::core::LogChannel::Mods,
                               std::format("mod '{}' failed: {}", script_path, res.error().message));
        }
    };

    for (const Str& entry : entries) {
        if (entry.ends_with(".luau") || entry.ends_with(".lua")) {
            eval_script(entry, entry);
        } else {
            eval_script(entry + ":data", entry + "/scripts/data.luau");
            eval_script(entry + ":control", entry + "/scripts/control.luau");
        }
    }
    ApplyModToggles();
}

bool DecompGameHost::Load(const sdk::HostServiceTable* services, bool is_reload) {
    if (!Init(services)) return false;
    if (is_reload) ++m_reload_count;
    LoadLocaleTomlsFromVfs(services);
    if (!is_reload && MountDiscFromVfs(services)) {
        if (!BootDecompRuntime()) {
            ENGINE_LOG_CH_WARN(::core::LogChannel::Game, "bof3-decomp boot returned false; running idle");
        }
    }
    if (!m_vanilla) {
        BootstrapModsFromVfs(services, nullptr, 0u);
    }
    if (sdk::SupportsUI(services)) {
        const WorldState world = m_booted ? ReadWorldState() : WorldState{};
        m_ui_bridge.PushFrameBindings(services, world, m_play_seconds, m_status_banner);
    }
    return true;
}

void DecompGameHost::Quiesce(const sdk::HostServiceTable* /*services*/, bool /*is_reload*/) noexcept {
    psx::DrainSPUWorker();
}

void DecompGameHost::ApplyPadInput(const sdk::GameInput& input) {
    static constexpr std::array<char, 34u> kDisconnectedPad = [] {
        std::array<char, 34u> buf{};
        buf.fill(static_cast<char>(0xFFu));
        return buf;
    }();
    const u16 wire = MapInputMaskToPsxWireMask(input.held_mask);
    const u16 active_low = static_cast<u16>(~wire);
    m_pad_buf[0] = 0x00;
    m_pad_buf[1] = 0x41;
    m_pad_buf[2] = static_cast<char>(active_low & 0xFFu);
    m_pad_buf[3] = static_cast<char>((active_low >> 8u) & 0xFFu);
    psx::SetPadBuffer(0, m_pad_buf);
    psx::SetPadBuffer(1, kDisconnectedPad);
    psx::RefreshPadBuffers();
}

void DecompGameHost::DrainAndSubmitAudio(const sdk::HostServiceTable* services) {
    if (!sdk::SupportsAudio(services) || services->audio->submit_pcm == nullptr) return;
    const usize frames = psx::PumpAndDrainStereoPcm(m_pcm_scratch.data(), kDecompPcmCapacityFrames);
    if (frames > 0u) {
        (void)services->audio->submit_pcm(services->host, m_pcm_scratch.data(), frames, psx::kAudioSampleRate);
    }
}

void DecompGameHost::Tick(const sdk::HostServiceTable* services, f64 dt) {
    m_services = services;
    if (!m_initialized) return;

    sdk::GameInput input{};
    if (sdk::SupportsPlay(services) && services->read_input(services->host, &input)) {
        if (input.width > 0u && input.height > 0u) {
            m_viewport_w = input.width;
            m_viewport_h = input.height;
            m_ui_bridge.SetViewportSize(m_viewport_w, m_viewport_h);
        }
        ApplyPadInput(input);
    }

    (void)m_ui_bridge.SyncReplacedScreensMask(services);
    m_dev_bridge.TickPending();

    if (m_booted && m_video) {
        m_video->ConfigureWidescreen(m_viewport_w, m_viewport_h, m_vanilla);
        if (psx::PendingVBlanks() == 0) {
            m_video->BeginFrame();
            m_booted = psx::ResumeGame();
            const auto movie = psx::LatestMovieFrame();
            m_video->SubmitMovieFrame(movie.rgba8, movie.width, movie.height, movie.active);
            m_video->EndFrame();
        }
        psx::DeliverCdSectors();
        psx::RunKernelVBlank();
        DrainAndSubmitAudio(services);
        psx::ConsumeOneVBlank();
    }

    ++m_tick_count;
    m_play_seconds += std::clamp(dt, 0.0, 0.1);
    if (m_luau) m_luau->SetCurrentTick(m_tick_count);

    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    m_ui_bridge.PushFrameBindings(services, world, m_play_seconds, m_status_banner);
}

void DecompGameHost::RenderExtract(const sdk::HostServiceTable* services, f64 /*alpha*/) const {
    if (!m_video || services == nullptr) return;
    m_video->FlushToEngine(*services, m_viewport_w, m_viewport_h, m_vanilla);
    if (!sdk::SupportsFrameHUD(services)) return;

    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    const Str mode = ActiveModeName(world);
    const Str location = std::format("area{:03d}", world.area_id);
    const std::array<sdk::HudCounter, 4> counters{{
        {"ticks", static_cast<usize>(m_tick_count)},
        {"area_id", static_cast<usize>(world.area_id)},
        {"encounter", static_cast<usize>(world.encounter)},
        {"zenny", static_cast<usize>(world.zenny)},
    }};
    const sdk::FrameHUD hud{
        .triangles = nullptr,
        .triangle_count = 0u,
        .labels = nullptr,
        .label_count = 0u,
        .active_mode = mode.c_str(),
        .status_banner = m_status_banner.c_str(),
        .location = location.c_str(),
        .pos_x = static_cast<::core::f32>(world.pos_x) / 65536.0f,
        .pos_y = static_cast<::core::f32>(world.pos_y) / 65536.0f,
        .pos_z = static_cast<::core::f32>(world.pos_z) / 65536.0f,
        .counters = counters.data(),
        .counter_count = counters.size(),
    };
    (void)services->submit_hud(services->host, &hud);
}

bool DecompGameHost::ExecuteCommand(StrView command_line, char* out_reply, usize capacity, usize* out_size) {
    return m_dev_bridge.Execute(command_line, out_reply, capacity, out_size);
}

Str DecompGameHost::ActiveModeName(const WorldState& world) const {
    if (!m_booted) return "Idle";
    switch (ReadScenePhase()) {
    case ScenePhase::BootOrFrontend:
        return "Title";
    case ScenePhase::AttractDemo:
        return "Title";
    case ScenePhase::Credits:
        return "EndingCredits";
    case ScenePhase::DevRoom:
        return "DevRoom";
    default:
        break;
    }
    if (world.has_battle) return "Battle";
    if (world.has_position) return "Field";
    return "Menu";
}

u64 DecompGameHost::ComputeStateCrc() const {
    const auto ram = psx::LowGuestRam();
    return ::core::Fnv1a64(std::as_bytes(ram));
}

bool DecompGameHost::QueryDomainJson(StrView domain_name, char* out_json, usize capacity, usize* out_size) const {
    const WorldState world = m_booted ? ReadWorldState() : WorldState{};
    const Str mode = ActiveModeName(world);
    const Str location = m_ui_bridge.ResolveAreaDisplayName(world.area_id);
    const f64 pos_x = static_cast<f64>(world.pos_x) / 65536.0;
    const f64 pos_y = static_cast<f64>(world.pos_y) / 65536.0;
    const f64 pos_z = static_cast<f64>(world.pos_z) / 65536.0;

    Str json;
    if (domain_name == "world" || domain_name == "stats") {
        json = std::format(
            R"({{"active_mode":"{}","mode":"{}","area":{},"location":"{}","pos_x":{:.4f},"pos_y":{:.4f},"pos_z":{:.4f},"rng":{},"ticks":{},"reloads":{},"zenny":{},"vanilla":{}}})",
            mode, mode, world.area_id, location, pos_x, pos_y, pos_z, world.rng_state, m_tick_count, m_reload_count,
            world.zenny, m_vanilla ? "true" : "false");
    } else if (domain_name == "field") {
        json = std::format(
            R"({{"active":{},"area_id":{},"area":"area{:03d}","location":"{}","x":{:.4f},"y":{:.4f},"z":{:.4f},"ticks":{}}})",
            world.has_position ? "true" : "false", world.area_id, world.area_id, location, pos_x, pos_y, pos_z,
            m_tick_count);
    } else if (domain_name == "battle") {
        json = std::format(R"({{"active":{},"encounter_id":{},"enemies":{},"round":{}}})",
                           world.has_battle ? "true" : "false", world.encounter, world.enemy_count, world.round);
    } else if (domain_name == "party") {
        json = std::format(R"({{"active_count":{},"zenny":{}}})", world.party_count, world.zenny);
    } else if (domain_name == "oracle") {
        json = std::format(
            R"({{"active_mode":"{}","area":"area{:03d}","scene":{},"step":{},"x":{:.4f},"y":{:.4f},"z":{:.4f},"rng":{},"game_tick":{},"state_crc":{},"zenny":{}}})",
            mode, world.area_id, world.scenario_id, world.scenario_step, pos_x, pos_y, pos_z, world.rng_state,
            m_tick_count, ComputeStateCrc(), world.zenny);
    } else {
        return false;
    }
    return WriteJsonReply(json, out_json, capacity, out_size);
}

bool DecompGameHost::SaveModuleState(std::vector<byte>& out_bytes) const {
    out_bytes.clear();
    std::vector<u8> raw;
    ::core::AppendLe<u32>(raw, kModuleStateMagic);
    ::core::AppendLe<u32>(raw, kModuleStateVersion);
    ::core::AppendLe<::core::u64>(raw, m_tick_count);
    ::core::AppendLe<u32>(raw, m_vanilla ? 1u : 0u);

    psx::SnapshotWriter writer(m_tick_count, 0u);
    std::vector<u8> meta_snap;
    SerializeModuleMeta(m_tick_count, meta_snap);
    if (writer.AddChunk(psx::kChunkMeta, meta_snap) != psx::SnapshotError::Ok) return false;
    if (m_booted) {
        if (writer.AddChunk(psx::kChunkLowRam, psx::LowGuestRam()) != psx::SnapshotError::Ok) return false;
        if (writer.AddChunk(psx::kChunkScratch, m_psx_scratchpad) != psx::SnapshotError::Ok) return false;
        std::vector<u8> arenas_snap;
        if (psx::ActiveArenas()->CaptureSnapshot(arenas_snap)) {
            if (writer.AddChunk(kChunkArenas, arenas_snap) != psx::SnapshotError::Ok) return false;
        }
        const std::span<const u8> prim_arena{&g_GfxNativePrimArena[0][0], sizeof(g_GfxNativePrimArena)};
        if (writer.AddChunk(kChunkPrimArena, prim_arena) != psx::SnapshotError::Ok) return false;
        std::vector<u8> imgs_snap;
        SerializeOverlayImages(m_overlays, imgs_snap);
        if (writer.AddChunk(psx::kChunkImages, imgs_snap) != psx::SnapshotError::Ok) return false;
        std::vector<u8> rbss_snap;
        SerializeResidentState(rbss_snap);
        if (writer.AddChunk(psx::kChunkResident, rbss_snap) != psx::SnapshotError::Ok) return false;
        if (const auto sites = psx::CurrentResumeSites(); sites.has_value()) {
            if (writer.AddChunk(psx::kChunkCoros, *sites) != psx::SnapshotError::Ok) return false;
        }
        std::vector<u8> krnl_snap;
        if (psx::CaptureVSyncSnapshot(krnl_snap)) {
            if (writer.AddChunk(psx::kChunkKernel, krnl_snap) != psx::SnapshotError::Ok) return false;
        }
        if (m_video) {
            std::vector<u8> vram_snap;
            std::vector<u8> gpu_snap;
            if (m_video->CaptureSnapshot(vram_snap, gpu_snap)) {
                if (writer.AddChunk(psx::kChunkVRAM, vram_snap) != psx::SnapshotError::Ok) return false;
                if (writer.AddChunk(psx::kChunkGPU, gpu_snap) != psx::SnapshotError::Ok) return false;
            }
            std::vector<u8> scene_snap;
            m_video->CaptureScene(scene_snap);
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
            if (console->memcards.CaptureSnapshot(mcrd_snap)) {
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

bool DecompGameHost::LoadModuleState(ByteSpan bytes) {
    ::core::ByteReader r(bytes);
    const auto magic = r.Le<u32>();
    const auto version = r.Le<u32>();
    const auto ticks = r.Le<::core::u64>();
    const auto vanilla = r.Le<u32>();
    const auto snap_size = r.Le<u32>();
    if (!magic || !version || !ticks || !vanilla || !snap_size) return false;
    if (*magic != kModuleStateMagic || *version != kModuleStateVersion) return false;
    const auto snap_span = r.Take(*snap_size);
    if (!snap_span || r.Remaining() != 0u) return false;

    const std::span<const u8> raw_snap{reinterpret_cast<const u8*>(snap_span->data()), snap_span->size()};
    psx::SnapshotReader reader;
    if (psx::SnapshotReader::Open(raw_snap, reader) != psx::SnapshotError::Ok) return false;

    const auto meta = reader.FindChunk(psx::kChunkMeta);
    if (!meta.has_value() || !ValidateModuleMeta(meta->data)) {
        ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                            "snapshot build fingerprint mismatch; refusing load from a different game module build");
        return false;
    }

    if (const auto ext = reader.FindChunk(kChunkExtended); ext.has_value()) {
        if (!ActiveExtendedState().Deserialize(ext->data)) return false;
    }
    if (m_booted) {
        std::optional<psx::ResumeSites> saved_sites;
        if (const auto coro = reader.FindChunk(psx::kChunkCoros);
            coro.has_value() && coro->data.size() == sizeof(psx::ResumeSites)) {
            psx::ResumeSites sites{};
            std::memcpy(sites.data(), coro->data.data(), sites.size());
            saved_sites = sites;
        }
        if (saved_sites.has_value() && !psx::CanResume(*saved_sites, &ResumeGameLoop)) {
            // Silently run SYS_Main until thread 0 reaches kMainResumeSite with runtime_initialized=true.
            const bool prev_fast = psx::IsFastCdLoadEnabled();
            const bool prev_skip = m_skip_logo_movie;
            m_skip_logo_movie = true;
            psx::SetFastCdLoad(true);
            constexpr u32 kMaxWarmupSteps = 2400u;
            for (u32 step = 0u; step < kMaxWarmupSteps && m_booted && !psx::CanResume(*saved_sites, &ResumeGameLoop);
                 ++step) {
                if (psx::PendingVBlanks() == 0) m_booted = psx::ResumeGame();
                psx::DeliverCdSectors();
                psx::RunKernelVBlank();
                psx::ConsumeOneVBlank();
            }
            psx::SetFastCdLoad(prev_fast);
            m_skip_logo_movie = prev_skip;
            if (!m_booted || !psx::CanResume(*saved_sites, &ResumeGameLoop)) {
                ENGINE_LOG_CH_ERROR(::core::LogChannel::Game,
                                    "snapshot warmup failed to reach compatible coroutine resume site");
                return false;
            }
        }
        if (const auto ram = reader.FindChunk(psx::kChunkLowRam); ram.has_value()) {
            (void)psx::RestoreLowGuestRam(ram->data);
        }
        if (const auto sp = reader.FindChunk(psx::kChunkScratch); sp.has_value()) {
            if (sp->data.size() == m_psx_scratchpad.size()) {
                std::memcpy(m_psx_scratchpad.data(), sp->data.data(), sp->data.size());
            }
        }
        if (const auto arenas = reader.FindChunk(kChunkArenas); arenas.has_value()) {
            (void)psx::ActiveArenas()->RestoreSnapshot(arenas->data);
        }
        if (const auto prim_arena = reader.FindChunk(kChunkPrimArena); prim_arena.has_value()) {
            if (prim_arena->data.size() == sizeof(g_GfxNativePrimArena)) {
                std::memcpy(&g_GfxNativePrimArena[0][0], prim_arena->data.data(), prim_arena->data.size());
            }
        }
        if (const auto imgs = reader.FindChunk(psx::kChunkImages); imgs.has_value()) {
            if (!DeserializeOverlayImages(m_overlays, imgs->data)) return false;
        }
        if (const auto rbss = reader.FindChunk(psx::kChunkResident); rbss.has_value()) {
            if (!DeserializeResidentState(rbss->data)) return false;
            ResetRestoredOrderingTables();
        }
        if (const auto krnl = reader.FindChunk(psx::kChunkKernel); krnl.has_value()) {
            (void)psx::RestoreVSyncSnapshot(krnl->data);
        }
        if (m_video) {
            const auto vram = reader.FindChunk(psx::kChunkVRAM);
            const auto gpu = reader.FindChunk(psx::kChunkGPU);
            if (vram.has_value() && gpu.has_value()) {
                (void)m_video->RestoreSnapshot(vram->data, gpu->data);
            }
            if (const auto scene = reader.FindChunk(kChunkScene); scene.has_value()) {
                m_video->RestoreScene(scene->data);
            }
        }
        if (const auto gext = reader.FindChunk(psx::kChunkGPUExt); gext.has_value()) {
            (void)psx::RestoreGPUGlobalsSnapshot(gext->data);
        }
        if (const auto owners = reader.FindChunk(psx::kChunkSceneOwners); owners.has_value()) {
            if (psx::ValidateSceneOwners(owners->data)) psx::RestoreSceneOwners(owners->data);
        }
        if (const auto cd = reader.FindChunk(psx::kChunkCd); cd.has_value()) {
            (void)psx::RestoreCdSnapshot(cd->data);
        }
        if (psx::Console* console = psx::ActiveConsole()) {
            if (const auto xa = reader.FindChunk(psx::kChunkXa); xa.has_value()) {
                (void)console->xa.RestoreSnapshot(xa->data);
            }
            if (const auto mcrd = reader.FindChunk(psx::kChunkMemCard); mcrd.has_value()) {
                (void)console->memcards.RestoreSnapshot(mcrd->data);
            }
        }
        if (const auto spu = reader.FindChunk(psx::kChunkSPU); spu.has_value()) {
            (void)psx::RestoreSPUSnapshot(spu->data);
        }
        if (const auto snd = reader.FindChunk(psx::kChunkSnd); snd.has_value()) {
            (void)psx::RestoreSndSnapshot(snd->data);
        }
        psx::ClearStereoPcmRing();
        if (saved_sites.has_value() && !psx::RestoreWorkers(*saved_sites, &ResumeGameLoop)) {
            ENGINE_LOG_CH_ERROR(::core::LogChannel::Game, "snapshot worker restore failed");
            return false;
        }
        m_overlays.NotifyAfterRestore();
    }

    m_tick_count = *ticks;
    SetVanillaMode(*vanilla != 0u);
    return true;
}

bool DecompGameHost::ReloadMods(const sdk::HostServiceTable* services, const sdk::StrView* mod_paths, usize mod_count) {
    const sdk::HostServiceTable* svc = services != nullptr ? services : m_services;
    BootstrapModsFromVfs(svc, mod_paths, mod_count);
    LoadLocaleTomlsFromVfs(svc);
    ++m_reload_count;
    m_status_banner = "Mods reloaded";
    return true;
}

bool DecompGameHost::PlayLogoMovie() {
    if (m_skip_logo_movie) return true;
    if (!m_disc) return false;
    constexpr u32 kDefaultLogoSectors = 1155u;
    constexpr StrView kLogoExe = "LOGO/LOGO.EXE";
    constexpr StrView kLogoStr = "LOGO/CAPCOM30.STR";
    const auto file = m_disc->Find(kLogoStr);
    const u32 sectors = (file.has_value() && file->size > 0u) ? (file->size / psx::kSectorSize) : kDefaultLogoSectors;
    const psx::LogoMovieSpec spec{
        .exe_path = kLogoExe,
        .path = kLogoStr,
        .sectors = sectors > 0u ? sectors : kDefaultLogoSectors,
        .is_pal = false,
    };
    const bool played = psx::PlayLogoMovie(*m_disc, spec);
    psx::ClearLatestMovieFrame();
    return played;
}

void DecompGameHost::SetVanillaMode(bool vanilla) noexcept {
    m_vanilla = vanilla;
    if (m_video) m_video->ConfigureWidescreen(m_viewport_w, m_viewport_h, m_vanilla);
    HookSystem::SetVanillaMode(vanilla);
    m_ui_bridge.SetVanillaMode(vanilla);
    ActiveTextI18nBridge().SetVanillaMode(vanilla);
    BindModHost({
        .luau = m_luau.get(),
        .rules = &m_runtime.Rules(),
        .frame_arena = nullptr,
        .vanilla = m_vanilla,
    });
}

bool DecompGameHost::SetLocaleTag(StrView bcp47) {
    if (m_vanilla) return false;
    if (!m_i18n.SetActiveLocaleTag(bcp47)) return false;
    m_active_locale.assign(bcp47);
    LoadLocaleTomlsFromVfs(m_services);
    return true;
}

void DecompGameHost::Shutdown(const sdk::HostServiceTable* /*services*/, bool /*is_reload*/) noexcept {
    if (!m_initialized) return;
    if (m_booted) {
        psx::ShutdownKernel();
        psx::DetachDisc();
        m_booted = false;
    }
    ResetFieldSceneCaches();
    psx::SetOrderingTableBuckets(nullptr);
    psx::SetOrderingTableWorldEnd(nullptr);
    psx::SetOrderingTableClip(nullptr);
    psx::SetPrimitiveOwner(nullptr);
    ClearModHost();
    m_luau.reset();
    ActiveTextI18nBridge().Clear();
    ActiveTextI18nBridge().Attach(nullptr, false);
    if (m_video) {
        psx::SetActiveVideo(nullptr);
        m_video.reset();
    }
    m_disc.reset();
    if (s_active_host == this) s_active_host = nullptr;
    m_initialized = false;
}

} // namespace bof3::bridge
