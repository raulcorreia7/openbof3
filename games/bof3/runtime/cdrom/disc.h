#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include "cdrom/disc_catalog.h" // IWYU pragma: export

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace core::memory {
class Arena;
}

namespace io {
class ByteSource;
}

namespace psx {

inline constexpr u32 kRawSectorSize = 2352u;
inline constexpr u32 kSectorSize = 2048u;
inline constexpr u32 kSectorDataOffset = 24u; // Mode 2 sync, header and subheader
inline constexpr u32 kXaSectorSize = 2336u;

inline constexpr std::array<u8, 12> kSectorSync = {0u,    0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu,
                                                   0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0u};

struct DiscCacheStats {
    u64 hits = 0u;
    u64 misses = 0u;

    [[nodiscard]] f64 HitRatePct() const noexcept {
        const u64 total = hits + misses;
        if (total == 0u) return 0.0;
        return (static_cast<f64>(hits) * 100.0) / static_cast<f64>(total);
    }
};

struct DiscFile {
    u32 lba = 0u;
    u32 size = 0u;
};

struct DiscFileEntry {
    Str path;
    u32 size = 0u;
};

// Injected range-read callback for streaming raw BIN/ISO/CUE sectors (e.g. HTTP LRU ByteSource / EngineVFS).
struct DiscByteReader {
    void* user_data = nullptr;
    usize (*read_range)(void* user_data, u64 offset, u8* dst, usize size) = nullptr;
    u64 (*total_size)(void* user_data) = nullptr;
    StrView (*cue_text)(void* user_data) = nullptr;
    Str (*describe)(void* user_data) = nullptr;
    void (*destroy)(void* user_data) = nullptr;
};

class IDiscFileSystem {
public:
    virtual ~IDiscFileSystem() = default;

    [[nodiscard]] virtual std::vector<DiscFileEntry> Files() const = 0;
    [[nodiscard]] virtual bool SupportsRange(StrView, u64) const { return true; }
    virtual usize ReadAt(StrView path, u64 offset, std::span<u8> out) = 0;
    [[nodiscard]] virtual Str Describe() const = 0;
};

class IDiscSource {
public:
    IDiscSource() = default;
    IDiscSource(const IDiscSource&) = delete;
    IDiscSource& operator=(const IDiscSource&) = delete;
    virtual ~IDiscSource() = default;

    virtual std::optional<DiscFile> Find(StrView path) = 0;
    [[nodiscard]] virtual StrView DataSerial() const { return {}; }
    virtual std::optional<DiscFile> TimingExtent(StrView path) { return Find(path); }
    virtual bool ReadSector(u32 lba, u8* raw) = 0;

    virtual std::span<const u8> SectorView(u32 lba, std::span<u8, kRawSectorSize> scratch) {
        return ReadSector(lba, scratch.data()) ? std::span<const u8>(scratch) : std::span<const u8>{};
    }

    [[nodiscard]] virtual std::span<const NativeAsset> NativeAssets() const { return {}; }
    virtual void BindSlotLbas(std::span<const u32> /*slot_lbas*/) {}
    [[nodiscard]] virtual Str Cue() const { return {}; }
    [[nodiscard]] virtual u32 TotalSectors() const { return 0u; }
    [[nodiscard]] virtual DiscCacheStats CacheStats() const { return {}; }
    [[nodiscard]] virtual Str Describe() const = 0;

    [[nodiscard]] virtual std::vector<u8> XaPcm(u32 /*lba*/, std::span<const u8> /*raw*/) const { return {}; }

    virtual std::optional<std::vector<u8>> ReadFile(StrView path);
    // Optional borrowed view, valid while this disc is alive. Null retains whole-file reads.
    [[nodiscard]] virtual std::unique_ptr<io::ByteSource> OpenFileRange(StrView path);
};

// Streaming VFS / ByteSource / callback disc factories (zero full-CD download).
std::unique_ptr<IDiscSource> OpenByteReaderDisc(DiscByteReader reader, DiscCatalog catalog = {});
std::unique_ptr<IDiscSource> OpenByteSourceDisc(std::shared_ptr<const io::ByteSource> source, StrView cue_text = {},
                                                Str description = {}, DiscCatalog catalog = {});

std::unique_ptr<IDiscSource> OpenSectorImage(std::unique_ptr<IDiscSource> source);
std::unique_ptr<IDiscSource> OpenDiscImage(StrView image_label, DiscCatalog catalog = {});
std::unique_ptr<IDiscSource> OpenCueImage(StrView cue);
std::unique_ptr<IDiscSource> OpenBinImage(StrView bin);

bool HoldsExtractedDisc(StrView folder, StrView boot_exe);

std::unique_ptr<IDiscSource> OpenFileDisc(std::unique_ptr<IDiscFileSystem> files, StrView boot_exe,
                                          DiscCatalog catalog = {});
std::unique_ptr<IDiscSource> OpenExtractedTree(StrView root, StrView boot_exe, DiscCatalog catalog = {},
                                               StrView prefix = {});
std::unique_ptr<IDiscSource> OpenMixedTree(StrView root, StrView cue, StrView boot_exe, DiscCatalog catalog = {});

std::unique_ptr<IDiscSource> LocateDisc(std::span<const Str> candidates, StrView boot_exe, DiscCatalog catalog = {});
std::unique_ptr<IDiscSource> LocateDisc(StrView selection, std::span<const Str> search_dirs, StrView boot_exe,
                                        DiscCatalog catalog = {});

StrView NormalizeDiscPathInto(StrView path, core::memory::Arena& arena) noexcept;
Str NormalizeDiscPath(StrView path);

std::optional<Str> SerialInSystemCnf(StrView text);

struct DiscVerifyResult {
    bool ok = false;
    std::optional<Str> found_serial;
    Str reason;
};

DiscVerifyResult VerifyDisc(IDiscSource& disc, StrView expected_serial, StrView boot_exe);

void ComposeSector(u32 lba, std::span<const u8> payload, u8* raw);

} // namespace psx
