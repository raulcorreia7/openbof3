#pragma once

#include <engine/core/scalars.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace psx {
class IDiscSource;
class IEventSink;
class XaDecoder;

struct CdLocation {
    u8 minute = 2;
    u8 second = 0;
    u8 sector = 0;
    u8 track = 0;
};

struct CdAtvVolume {
    u8 left_to_left = 128;
    u8 left_to_right = 0;
    u8 right_to_right = 128;
    u8 right_to_left = 0;
};

class CdDrive {
public:
    static constexpr usize kResultBytes = 8U;
    static constexpr usize kRawSectorBytes = 2352U;
    // Retail EMI streaming uses a 23-slot ring (indices 1..0x17); exceeding 22 sectors
    // per VBlank overwrites unconsumed slots in CD_OnReady and triggers retry storms.
    static constexpr usize kFastLoadSectorsPerFrame = 22U;

    using CallbackFn = void (*)(unsigned char intr, unsigned char* result);

    void SetXaDecoder(XaDecoder* xa) noexcept { m_xa = xa; }

    void SetEventSink(IEventSink* sink) noexcept { m_event_sink = sink; }

    void Reset();
    void AttachDisc(IDiscSource& source);

    [[nodiscard]] IDiscSource* AttachedDisc() const noexcept { return m_source; }

    void DetachDisc() noexcept {
        m_source = nullptr;
        ++m_disc_asset_epoch;
    }

    void SetFastLoad(bool enabled) noexcept { m_fast_load = enabled; }

    [[nodiscard]] bool FastLoadEnabled() const noexcept { return m_fast_load; }

    void SetAssetCacheEnabled(bool enabled) noexcept { m_asset_cache_enabled = enabled; }

    [[nodiscard]] bool AssetCacheEnabled() const noexcept { return m_asset_cache_enabled; }

    void SetDeterministicMode(bool enabled) noexcept { m_deterministic_mode = enabled; }

    [[nodiscard]] bool DeterministicMode() const noexcept { return m_deterministic_mode; }

    void BumpDiscAssetEpoch() noexcept { ++m_disc_asset_epoch; }

    [[nodiscard]] u64 DiscAssetEpoch() const noexcept { return m_disc_asset_epoch; }

    static void RegisterAllowedCallback(CallbackFn cb) noexcept;

    void SetSyncCallback(CallbackFn cb) noexcept {
        RegisterAllowedCallback(cb);
        m_cbsync = cb;
    }

    void SetReadyCallback(CallbackFn cb) noexcept {
        RegisterAllowedCallback(cb);
        m_cbready = cb;
    }

    [[nodiscard]] CallbackFn SyncCallback() const noexcept { return m_cbsync; }

    [[nodiscard]] CallbackFn ReadyCallback() const noexcept { return m_cbready; }

    [[nodiscard]] CdLocation Pos() const noexcept { return m_pos; }

    void SyncFromPsyqGlobals() noexcept;
    void SyncToPsyqGlobals() const noexcept;
    void InitInterrupts() noexcept;
    int ExecuteCommand(u8 raw_command, const u8* param, u8* result);
    int ControlWrite(u8 command, const u8* param, u8* result, bool async_ack = false);
    int Sync(u8* result) const;
    int Ready(u8* result) const;
    int GetSector(void* destination, int words);
    int ReadSectors(int sectors, u32* buffer, int mode);
    // Keep sector access, drive timing and callbacks when the guest does not consume the payload.
    void ReadForTiming(int sectors, int mode);
    /// Include a cold ISO file lookup in the pending read's startup time.
    void IncludeFileLookup() noexcept;
    int ReadSync(u8* result) const;
    int SetVolume(const CdAtvVolume& volume) const;
    void DeliverSectors(usize fast_cap = kFastLoadSectorsPerFrame, bool is_pal = false);

    [[nodiscard]] bool IsReading() const noexcept { return m_reading || m_read_remaining > 0; }

    [[nodiscard]] bool IsDataLoading() const noexcept;

    [[nodiscard]] u32 HeadLba() const noexcept { return m_head_lba; }

    void SetHeadLba(u32 lba) noexcept { m_head_lba = lba; }

    [[nodiscard]] bool MotorRunning() const noexcept { return m_motor; }

    [[nodiscard]] u64 PendingCommandCycles() const noexcept { return m_pending_cmd_cycles; }

    void CompletePendingCommandNow();

    [[nodiscard]] u64 ReadDelayCycles() const noexcept { return m_read_delay_cycles; }

    [[nodiscard]] static u64 SeekCycles(u32 from_lba, u32 to_lba) noexcept;

    [[nodiscard]] static u64 CyclesPerVBlank(bool is_pal = false) noexcept;
    [[nodiscard]] static u64 SectorCycles(bool double_speed) noexcept;
    [[nodiscard]] static u64 ReadStartOverheadCycles() noexcept;
    [[nodiscard]] static u64 StreamStopCycles() noexcept;

    [[nodiscard]] static usize SnapshotSize() noexcept;
    [[nodiscard]] bool CaptureSnapshot(std::vector<u8>& out) const;
    [[nodiscard]] static bool ValidateSnapshot(std::span<const u8> data) noexcept;
    [[nodiscard]] bool RestoreSnapshot(std::span<const u8> data);

    [[nodiscard]] static u32 PosToLba(const CdLocation& pos) noexcept;

private:
    void CacheResult(const u8* result, usize size, int interrupt);
    void CopyLastResult(u8* result, usize size) const;
    void StatusResult(u8* result, int interrupt);
    [[nodiscard]] u64 CurrentSectorCycles() const noexcept;
    [[nodiscard]] u8 BuildStatusByte() const noexcept;
    [[nodiscard]] bool IsAdpcm() const noexcept;
    [[nodiscard]] bool PassesFilter() const noexcept;
    void FlushAudioBuffers() const;
    void CancelPendingCommand() noexcept;
    void SchedulePendingCommand(u8 command, u64 delay_cycles, const u8* result_bytes, usize result_size);
    void NotifySyncComplete();
    void CompletePendingCommand();
    [[nodiscard]] u64 ComputeReadStartupDelay(u32 target_lba, bool is_2x) const noexcept;
    [[nodiscard]] bool DrainReadDelay(u64& cycles, u32 target_lba) noexcept;
    void FinishOrSchedule(u8 raw_command, u64 delay_cycles, u8* result);
    int ExecuteSeekCommand(u8 raw_command, u8* result);
    int ExecuteDelayedCommand(u8 raw_command, u8* result);
    void StartReading();
    void StopReading();
    void SeekToPosition();
    void GetLocLResult(u8* result);
    bool LoadSector();
    bool StepSector();
    int BeginRead(int sectors, u32* buffer, int mode);
    void AdvanceAsyncRead(u64 cycles);
    int ApplyParamCommand(u8 raw_command, const u8* param, u8* result);
    void DeliverFastSectors(usize fast_cap);

    IDiscSource* m_source = nullptr;
    XaDecoder* m_xa = nullptr;
    IEventSink* m_event_sink = nullptr;

    std::array<u8, kRawSectorBytes> m_raw{};
    std::array<u8, kResultBytes> m_last_result{};
    std::array<u8, kResultBytes> m_pending_result{};
    usize m_last_result_size = 0;
    usize m_pending_result_size = 0;
    int m_last_interrupt = 2; // CdlComplete
    u32 m_lba = 0;
    u32 m_head_lba = 0;
    unsigned m_getsector_calls = 0;
    u8 m_filter_file = 0;
    u8 m_filter_channel = 0;
    u64 m_cycle_budget = 0;
    u64 m_pending_cmd_cycles = 0;
    u64 m_read_delay_cycles = 0;
    u8 m_pending_cmd = 0;
    bool m_pending_has_result = false;
    bool m_motor = true;
    bool m_last_speed_2x = true;
    bool m_reading = false;
    bool m_valid = false;
    bool m_has_header = false;
    bool m_consumed = false;
    bool m_fast_load = false;
    bool m_asset_cache_enabled = false;
    bool m_deterministic_mode = false;
    u64 m_disc_asset_epoch = 1ULL;

    u8* m_read_buffer = nullptr;
    u32 m_read_lba = 0;
    int m_read_remaining = 0;
    usize m_read_written = 0;
    usize m_read_sector_size = 0;
    usize m_read_sector_offset = 0;

    CdLocation m_pos{};
    u8 m_mode = 0;
    u8 m_com = 0;
    int m_status = 0x02;
    CallbackFn m_cbsync = nullptr;
    CallbackFn m_cbready = nullptr;
};

bool AttachDisc(IDiscSource& source);

void DetachDisc();

IDiscSource* AttachedDisc();

void DeliverCdSectors();

void SetFastCdLoad(bool enabled);

[[nodiscard]] bool IsFastCdLoadEnabled();

void SetAssetCacheEnabled(bool enabled);

[[nodiscard]] bool IsAssetCacheEnabled() noexcept;

void SetDeterministicMode(bool enabled);

[[nodiscard]] bool IsDeterministicMode() noexcept;

void BumpDiscAssetEpoch();

[[nodiscard]] u64 DiscAssetEpoch() noexcept;

[[nodiscard]] bool CaptureCdSnapshot(std::vector<u8>& out);

[[nodiscard]] bool RestoreCdSnapshot(std::span<const u8> data);

} // namespace psx
