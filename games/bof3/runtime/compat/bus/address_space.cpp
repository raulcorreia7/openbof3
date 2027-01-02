#include "compat/bus/address_space.h"

#include <engine/core/hash.hpp>

#include "compat/bus/arena.h"
#include "compat/compat_platform.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <span>

#if defined(__linux__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
  #include <link.h>
#elif defined(__APPLE__)
  #include <mach-o/dyld.h>
  #include <mach-o/loader.h>
#elif defined(_WIN32)
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  // psapi.h requires the Windows handle and calling convention declarations.
  #include <psapi.h>
#endif

namespace psx {
namespace {

struct ProcessImageRange {
    uptr begin = 0u;
    uptr end = 0u;
    u64 build_id = 0u;
};

#if defined(__linux__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
struct ElfModuleSearch {
    uptr target = 0u;
    ProcessImageRange image{};
};

[[nodiscard]] u64 ReadBuildId(std::span<const u8> notes) noexcept {
    // The GNU build-id descriptor follows the four-byte, null-terminated owner name.
    constexpr usize kWord = sizeof(u32);
    const auto padded = [](u32 bytes) {
        return (static_cast<u64>(bytes) + kWord - 1u) & ~(static_cast<u64>(kWord) - 1u);
    };
    while (notes.size() >= sizeof(ElfW(Nhdr))) {
        ElfW(Nhdr) header{};
        std::memcpy(&header, notes.data(), sizeof(header));
        notes = notes.subspan(sizeof(header));
        const auto size = padded(header.n_namesz) + padded(header.n_descsz);
        if (size > notes.size()) break;
        if (header.n_type == NT_GNU_BUILD_ID && header.n_namesz == sizeof("GNU") && header.n_descsz != 0u &&
            std::memcmp(notes.data(), "GNU", sizeof("GNU")) == 0) {
            return ::core::Fnv1a64(notes.subspan(sizeof("GNU"), header.n_descsz));
        }
        notes = notes.subspan(static_cast<usize>(size));
    }
    return 0u;
}

[[nodiscard]] u64 ElfBuildId(const dl_phdr_info& info) noexcept {
    const std::span headers{info.dlpi_phdr, info.dlpi_phnum};
    for (const auto& note : headers) {
        if (note.p_type != PT_NOTE || !note.p_filesz) continue;
        const auto contains = [&note](const auto& segment) {
            return segment.p_type == PT_LOAD && (segment.p_flags & PF_R) && segment.p_vaddr <= note.p_vaddr &&
                   segment.p_filesz >= note.p_filesz &&
                   note.p_vaddr - segment.p_vaddr <= segment.p_filesz - note.p_filesz;
        };
        if (!std::ranges::any_of(headers, contains)) continue;
        const auto* start = reinterpret_cast<const u8*>(info.dlpi_addr + note.p_vaddr);
        if (const auto id = ReadBuildId({start, note.p_filesz}); id != 0u) return id;
    }
    return 0u;
}

int FindModulePhdrCallback(struct dl_phdr_info* info, usize /*size*/, void* data) noexcept {
    auto* search = static_cast<ElfModuleSearch*>(data);
    if (info == nullptr || search == nullptr) return 0;

    if (search->target == 0u) {
        if (info->dlpi_name != nullptr && info->dlpi_name[0] != '\0') return 0;
    }

    uptr min_addr = std::numeric_limits<uptr>::max();
    uptr max_addr = 0u;
    bool contains_target = (search->target == 0u);
    for (u16 i = 0u; i < info->dlpi_phnum; ++i) {
        const auto& phdr = info->dlpi_phdr[i];
        if (phdr.p_type != PT_LOAD || phdr.p_memsz == 0u) continue;
        const uptr seg_begin = static_cast<uptr>(info->dlpi_addr) + static_cast<uptr>(phdr.p_vaddr);
        const uptr seg_end = seg_begin + static_cast<uptr>(phdr.p_memsz);
        if (seg_end < seg_begin) continue;
        min_addr = std::min(min_addr, seg_begin);
        max_addr = std::max(max_addr, seg_end);
        if (search->target != 0u && search->target >= seg_begin && search->target < seg_end) {
            contains_target = true;
        }
    }
    if (contains_target && min_addr < max_addr) {
        search->image = {.begin = min_addr, .end = max_addr, .build_id = ElfBuildId(*info)};
        return 1;
    }
    return 0;
}

ProcessImageRange QueryImageRange(uptr target) noexcept {
    ElfModuleSearch search{.target = target};
    dl_iterate_phdr(&FindModulePhdrCallback, &search);
    return search.image;
}
#elif defined(__APPLE__)
ProcessImageRange QueryMacImageRange(u32 idx) noexcept {
    const struct mach_header* hdr = _dyld_get_image_header(idx);
    if (hdr == nullptr) return {};
    const auto slide = static_cast<uptr>(_dyld_get_image_vmaddr_slide(idx));
    u64 build_id = 0u;
    uptr min_addr = std::numeric_limits<uptr>::max();
    uptr max_addr = 0u;
    if (hdr->magic == MH_MAGIC_64) {
        const auto* hdr64 = reinterpret_cast<const struct mach_header_64*>(hdr);
        const auto* cmd = reinterpret_cast<const struct load_command*>(hdr64 + 1);
        for (u32 i = 0u; i < hdr64->ncmds; ++i) {
            if (cmd->cmd == LC_UUID) {
                build_id = ::core::Fnv1a64(std::span{reinterpret_cast<const uuid_command*>(cmd)->uuid});
            } else if (cmd->cmd == LC_SEGMENT_64) {
                const auto* seg = reinterpret_cast<const struct segment_command_64*>(cmd);
                if (seg->vmsize > 0u && std::strcmp(seg->segname, "__PAGEZERO") != 0) {
                    const uptr b = slide + static_cast<uptr>(seg->vmaddr);
                    const uptr e = b + static_cast<uptr>(seg->vmsize);
                    if (e > b) {
                        min_addr = std::min(min_addr, b);
                        max_addr = std::max(max_addr, e);
                    }
                }
            }
            cmd = reinterpret_cast<const struct load_command*>(reinterpret_cast<const u8*>(cmd) + cmd->cmdsize);
        }
    }
    return min_addr < max_addr ? ProcessImageRange{.begin = min_addr, .end = max_addr, .build_id = build_id}
                               : ProcessImageRange{};
}

ProcessImageRange QueryImageRange(uptr target) noexcept {
    const u32 count = _dyld_image_count();
    if (target == 0u) return count > 0u ? QueryMacImageRange(0u) : ProcessImageRange{};
    for (u32 i = 0u; i < count; ++i) {
        const ProcessImageRange r = QueryMacImageRange(i);
        if (target >= r.begin && target < r.end) return r;
    }
    return {};
}
#elif defined(_WIN32)
ProcessImageRange QueryImageRange(uptr target) noexcept {
    HMODULE mod_handle = nullptr;
    if (target == 0u) {
        mod_handle = GetModuleHandleW(nullptr);
    } else if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(target), &mod_handle) == 0) {
        mod_handle = nullptr;
    }
    if (mod_handle == nullptr) return {};
    MODULEINFO mod{};
    if (GetModuleInformation(GetCurrentProcess(), mod_handle, &mod, sizeof(mod)) != 0) {
        const auto base = reinterpret_cast<uptr>(mod.lpBaseOfDll);
        const auto* dos = static_cast<const IMAGE_DOS_HEADER*>(mod.lpBaseOfDll);
        const auto* image = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uptr>(dos->e_lfanew));
        const auto stamp = ::core::Fnv1a64MixU64(image->FileHeader.TimeDateStamp, image->OptionalHeader.CheckSum);
        return {.begin = base, .end = base + static_cast<uptr>(mod.SizeOfImage), .build_id = stamp};
    }
    return {};
}
#else
ProcessImageRange QueryImageRange(uptr /*target*/) noexcept {
    return {};
}
#endif

ProcessImageRange MainExecutableImageRange() noexcept {
    static const ProcessImageRange s_range = QueryImageRange(0u);
    return s_range;
}

ProcessImageRange ImageRangeForAddress(const void* address) noexcept {
    if (address == nullptr) return MainExecutableImageRange();
    const ProcessImageRange found = QueryImageRange(reinterpret_cast<uptr>(address));
    return found.begin < found.end ? found : MainExecutableImageRange();
}

constexpr u32 kTcbTablePointer = 0x80000110u;
constexpr u32 kTcbTable = 0x8000E000u;
constexpr usize kGuestRamAlign = 16u;
constexpr usize kMaxResidentRegions = 16384u;
constexpr u32 kResidentWindowBase = 0x40000000u;
constexpr u32 kResidentWindowSize = 0x40000000u;
constexpr usize kResidentAlign = 16u;
constexpr u32 kMainStaticBase = 0x20000000u;
constexpr u32 kModuleStaticBase = 0xC0000000u;
constexpr u32 kStaticWindowSize = 0x20000000u;
constexpr u64 kGPUTagTermAddr = 0x00FFFFFFFFFFFFFFULL;
constexpr unsigned kHighWordShift = 32u;

alignas(kGuestRamAlign) u8 s_static_anchor = 0u;
const u8* s_static_anchor_override = nullptr;
ProcessImageRange s_static_image_range{};

struct ResidentRegion {
    u8* host_base = nullptr;
    usize size = 0u;
    u32 guest_base = 0u;
};

struct HostRegionEntry {
    uptr host_begin = 0u;
    usize size = 0u;
    u32 guest_base = 0u;
};

alignas(kGuestRamAlign) std::array<u8, kRamSize> s_guest_ram{};

std::array<ResidentRegion, kMaxResidentRegions> s_resident_regions{};
std::array<HostRegionEntry, kMaxResidentRegions> s_resident_host_index{};
usize s_resident_region_count = 0u;
u32 s_resident_next_offset = 0u;
bool s_resident_host_index_dirty = false;
uptr s_resident_min = std::numeric_limits<uptr>::max();
uptr s_resident_max = 0u;
bool s_gpu_tag_host_fallback = false;

void EnsureResidentHostIndex() noexcept {
    if (!s_resident_host_index_dirty) return;
    for (usize i = 0u; i < s_resident_region_count; ++i) {
        const ResidentRegion& r = s_resident_regions[i];
        s_resident_host_index[i] = HostRegionEntry{
            .host_begin = reinterpret_cast<uptr>(r.host_base),
            .size = r.size,
            .guest_base = r.guest_base,
        };
    }
    std::sort(s_resident_host_index.begin(),
              s_resident_host_index.begin() + static_cast<isize>(s_resident_region_count),
              [](const HostRegionEntry& a, const HostRegionEntry& b) noexcept { return a.host_begin < b.host_begin; });
    s_resident_host_index_dirty = false;
}

const ResidentRegion* FindResident(u32 address) noexcept {
    const std::span regions(s_resident_regions.data(), s_resident_region_count);
    const auto it = std::ranges::upper_bound(regions, address, {}, &ResidentRegion::guest_base);
    if (it == regions.begin()) return nullptr;
    const auto& region = *(it - 1);
    return address - region.guest_base < region.size ? &region : nullptr;
}

bool InImageRange(ProcessImageRange img, uptr addr) noexcept {
    return img.begin < img.end && addr >= img.begin && addr < img.end;
}

bool IsStaticWindowAddress(u32 address) noexcept {
    return (address - kMainStaticBase < kStaticWindowSize) || (address - kModuleStaticBase < kStaticWindowSize);
}

u32 PackWindowAddress(ProcessImageRange img, const u8* anchor, u32 base, uptr addr) noexcept {
    if (anchor == nullptr || !InImageRange(img, addr)) return 0u;
    const uptr offset = addr - img.begin;
    if (offset < kStaticWindowSize) return base + static_cast<u32>(offset);
    return 0u;
}

u8* UnpackWindowAddress(ProcessImageRange img, const u8* anchor, u32 base, u32 address) noexcept {
    if (anchor == nullptr || img.begin >= img.end) return nullptr;
    const u32 rel = address - base;
    if (rel >= kStaticWindowSize) return nullptr;
    const uptr target = img.begin + rel;
    if (target < img.begin || target >= img.end) return nullptr;
    const auto anchor_addr = reinterpret_cast<uptr>(anchor);
    const isize delta =
        target >= anchor_addr ? static_cast<isize>(target - anchor_addr) : -static_cast<isize>(anchor_addr - target);
    return const_cast<u8*>(anchor) + delta;
}

u32 PackStaticAddress(uptr addr) noexcept {
    if (const u32 packed = PackWindowAddress(MainExecutableImageRange(), &s_static_anchor, kMainStaticBase, addr);
        packed != 0u) {
        return packed;
    }
    return PackWindowAddress(s_static_image_range, s_static_anchor_override, kModuleStaticBase, addr);
}

u8* UnpackStaticAddress(u32 address) noexcept {
    if (!IsStaticWindowAddress(address)) return nullptr;
    if (address - kMainStaticBase < kStaticWindowSize) {
        return UnpackWindowAddress(MainExecutableImageRange(), &s_static_anchor, kMainStaticBase, address);
    }
    return UnpackWindowAddress(s_static_image_range, s_static_anchor_override, kModuleStaticBase, address);
}

} // namespace

u64 NativeImageLayout(uptr anchor) noexcept {
    const auto image = QueryImageRange(anchor);
    if (anchor < image.begin || anchor >= image.end) return 0u;
    const auto identity = ::core::Fnv1a64MixU64(image.build_id, image.end - image.begin);
    return ::core::Fnv1a64MixU64(identity, anchor - image.begin);
}

void SetStaticImageAnchor(const void* anchor) noexcept {
    s_static_anchor_override = static_cast<const u8*>(anchor);
    s_static_image_range = anchor != nullptr ? ImageRangeForAddress(anchor) : ProcessImageRange{};
}

void ClearResidentRegions() noexcept {
    s_resident_region_count = 0u;
    s_resident_next_offset = 0u;
    s_resident_host_index_dirty = false;
    s_resident_min = std::numeric_limits<uptr>::max();
    s_resident_max = 0u;
}

void RegisterResidentRegion(u8* host_base, usize size) noexcept {
    if (host_base == nullptr || size == 0u || s_resident_region_count >= kMaxResidentRegions ||
        size > std::numeric_limits<usize>::max() - (kResidentAlign - 1u)) {
        return;
    }
    const usize aligned = (size + (kResidentAlign - 1u)) & ~(kResidentAlign - 1u);
    if (aligned > static_cast<usize>(kResidentWindowSize - s_resident_next_offset)) return;
    s_resident_regions[s_resident_region_count++] = ResidentRegion{
        .host_base = host_base,
        .size = size,
        .guest_base = kResidentWindowBase + s_resident_next_offset,
    };
    s_resident_next_offset += static_cast<u32>(aligned);
    s_resident_host_index_dirty = true;
    const auto begin = reinterpret_cast<uptr>(host_base);
    s_resident_min = std::min(s_resident_min, begin);
    s_resident_max = std::max(s_resident_max, begin + size);
}

bool FitsSnapshotRegion(u32 address, u64 size) noexcept {
    const auto fits = [address, size](u32 base, usize capacity) {
        const auto offset = address - base;
        return size != 0u && offset < capacity && size <= capacity - offset;
    };
    if (const auto* region = FindResident(address)) return fits(region->guest_base, region->size);
    return fits(kRamBase, LowGuestRam().size()) || fits(kScratchpadBase, kScratchpadSize) ||
           std::ranges::any_of(kArenaTable,
                               [&fits](const ArenaDesc& arena) { return fits(arena.ps1_base, arena.size); });
}

bool IsValidGuestAddress(u32 address) noexcept {
    return HostPointer(address) != nullptr;
}

u8* HostPointer(u32 address) noexcept {
    if (u8* arena_ptr = ActiveArenas()->Resolve(address); arena_ptr != nullptr) return arena_ptr;
    if (InRam(address)) return s_guest_ram.data() + (address - kRamBase);
    if (address - kResidentWindowBase < s_resident_next_offset) {
        const auto* region = FindResident(address);
        return region ? region->host_base + (address - region->guest_base) : nullptr;
    }
    if (IsStaticWindowAddress(address)) return UnpackStaticAddress(address);
    return nullptr;
}

u32 GuestAddress(const void* host) noexcept {
    if (const u32 arena_addr = ActiveArenas()->GuestAddress(host); arena_addr != 0u) return arena_addr;
    const auto addr = reinterpret_cast<uptr>(host);
    const auto ram_base = reinterpret_cast<uptr>(s_guest_ram.data());
    if (addr >= ram_base && addr - ram_base < kRamSize) {
        return kRamBase + static_cast<u32>(addr - ram_base);
    }
    return 0u;
}

u32 PackableGuestAddress(const void* host) noexcept {
    if (host == nullptr) return 0u;
    if (const u32 guest = GuestAddress(host); guest != 0u) return guest;
    const auto addr = reinterpret_cast<uptr>(host);
    if (s_resident_region_count > 0u && addr >= s_resident_min && addr < s_resident_max) {
        EnsureResidentHostIndex();
        const std::span index(s_resident_host_index.data(), s_resident_region_count);
        const auto it = std::ranges::upper_bound(index, addr, {}, &HostRegionEntry::host_begin);
        if (it != index.begin()) {
            const HostRegionEntry& e = *(it - 1);
            if (addr >= e.host_begin && addr - e.host_begin < e.size) {
                return e.guest_base + static_cast<u32>(addr - e.host_begin);
            }
        }
    }
    return PackStaticAddress(reinterpret_cast<uptr>(host));
}

u64 EncodeGPUTagAddress(const void* host) noexcept {
    const auto raw = reinterpret_cast<uptr>(host);
    if (raw == 0u) return 0ULL;
    const auto masked = static_cast<u64>(raw) & kGPUTagTermAddr;
    if (masked == kGPUTagTermAddr || raw == std::numeric_limits<uptr>::max()) return kGPUTagTermAddr;
    if (const u32 guest = PackableGuestAddress(host); guest != 0u) return static_cast<u64>(guest);
    if ((static_cast<u64>(raw) >> kHighWordShift) == 0u && HostPointer(static_cast<u32>(raw)) != nullptr) {
        return static_cast<u64>(raw);
    }
    s_gpu_tag_host_fallback = true;
    return masked;
}

bool HasGPUTagHostFallback() noexcept {
    return s_gpu_tag_host_fallback;
}

void ClearGPUTagHostFallback() noexcept {
    s_gpu_tag_host_fallback = false;
}

void* DecodeGPUTagAddress(u64 addr) noexcept {
    const u64 masked = addr & kGPUTagTermAddr;
    if (masked == kGPUTagTermAddr || masked == 0ULL) return nullptr;
    if ((masked >> kHighWordShift) == 0ULL) {
        if (u8* host = HostPointer(static_cast<u32>(masked)); host != nullptr) return host;
    }
    s_gpu_tag_host_fallback = true;
    return reinterpret_cast<void*>(static_cast<uptr>(masked));
}

void ResetGuestRam() noexcept {
    s_guest_ram.fill(0u);
}

std::span<const u8> LowGuestRam() noexcept {
    constexpr usize kLowGuestRamBytes = 0x10000u;
    return {s_guest_ram.data(), kLowGuestRamBytes};
}

bool RestoreLowGuestRam(std::span<const u8> bytes) noexcept {
    constexpr usize kLowGuestRamBytes = 0x10000u;
    if (bytes.size() != kLowGuestRamBytes) return false;
    std::memcpy(s_guest_ram.data(), bytes.data(), kLowGuestRamBytes);
    return true;
}

void SeedKernelRam() {
    psx::compat::MemoryCopy(HostPointer(kTcbTablePointer), &kTcbTable, sizeof(kTcbTable));
}

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void* psx_host_ptr(u32 address) {
    return psx::HostPointer(address);
}

u32 psx_guest_addr(const void* host) {
    return psx::PackableGuestAddress(host);
}

int psx_fits_snapshot_region(u32 address, u64 size) {
    return psx::FitsSnapshotRegion(address, size) ? 1 : 0;
}

u64 psx_ot_encode_addr(uptr addr) {
    return psx::EncodeGPUTagAddress(reinterpret_cast<const void*>(addr));
}

void* psx_ot_decode_addr(u64 addr) {
    return psx::DecodeGPUTagAddress(addr);
}
}
// NOLINTEND(readability-identifier-naming)
