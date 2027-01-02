#include "compat/cdrom/cd.h"

#include "compat/bus/address_space.h"
#include "compat/bus/console.h"
#include "compat/bus/event_sink.h"
#include "compat/cdrom/bcd.h"
#include "compat/cdrom/disc.h"
#include "compat/cdrom/xa_decoder.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/kernel.h"
#include "compat/kernel/vsync.h"
#include "compat/psyq/_backend.h"
#include "compat/psyq/kernel.h"
#include "compat/psyq/libcd.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
void PsxBackend_KernelRaise(unsigned int desc, unsigned int spec);
void PsxBackend_SpuWrite(unsigned int reg_offset, unsigned short value);
unsigned short PsxBackend_SpuRead(unsigned int reg_offset);

constexpr usize kPsyqCommandNameSlots = 32;
constexpr usize kPsyqInterruptNameSlots = 8;

CdlCB CD_cbsync;
CdlCB CD_cbready;
int CD_debug;
u8 CD_status;
CdlLOC CD_pos = {2, 0, 0, 0};
u8 CD_mode;
u8 CD_com;
char* CD_comstr[kPsyqCommandNameSlots];
char* CD_intstr[kPsyqInterruptNameSlots];
}

// NOLINTEND(readability-identifier-naming)

namespace psx {
static_assert(CdDrive::kRawSectorBytes == kRawSectorSize);

namespace {
constexpr u32 kWordBytes = 4U;
constexpr u32 kLeadInFrames = 150;

constexpr u32 kSPUMainVolumeLeft = 0x180U;
constexpr u32 kSPUMainVolumeRight = 0x182U;
constexpr u32 kSPUMainVolumeCurrentLeft = 0x1B8U;
constexpr u32 kSPUMainVolumeCurrentRight = 0x1BAU;
constexpr u32 kSPUControl = 0x1AAU;
constexpr u32 kSPUCdVolumeLeft = 0x1B0U;
constexpr u32 kSPUCdVolumeRight = 0x1B2U;
constexpr u16 kSPUUnityVolume = 0x3FFFU;
constexpr u16 kSPUControlOn = 0xC001U;

constexpr int kParamMissingError = -2;

constexpr u8 kSubmodeRealtime = 0x40;
constexpr usize kAddressOffset = 12;
constexpr usize kHeaderGetSize = 12;
constexpr usize kStatusResultBytes = 4;

// PS1 hardware CD-ROM drive timings in R3000A CPU cycles (33.8688 MHz, PSX-SPX
// "CDROM - Response Timings" / KSM-440ACM drive specs).
constexpr u64 kCPUHz = 33'868'800ULL;
// Round the same field duration used by the SPU to the nearest whole CPU cycle.
constexpr u64 kCyclesPerVBlankNtsc = (kCPUHz * kNtscRateDen + kNtscRateNum / 2U) / kNtscRateNum;
constexpr u64 kCyclesPerVBlankPal = (kCPUHz * kPalRateDen + kPalRateNum / 2U) / kPalRateNum;
constexpr u64 kSectorCycles1x = kCPUHz / 75ULL;  // 451,584 cycles (13.33 ms)
constexpr u64 kSectorCycles2x = kCPUHz / 150ULL; // 225,792 cycles (6.67 ms)
constexpr u64 kMaxBudgetSectors = 16ULL;
constexpr u64 kFirstResponseCycles = 0xC4E1ULL;      // ~1.49 ms INT3 ACK
constexpr u64 kSeekMinCycles = 0x10000ULL;           // ~1.94 ms zero-distance settle
constexpr u64 kSeekBaseCycles = 677'376ULL;          // 20 ms track jump base
constexpr u64 kSeekFullStrokeCycles = 15'240'960ULL; // 450 ms full-disc stroke
constexpr u64 kDiscSectors = 333'000ULL;             // 74 min disc capacity
constexpr u64 kSpinUpCycles = kCPUHz;                // 1.0 s spindle spin-up
constexpr u64 kSpeedSwitchCycles = 5'080'320ULL;     // 150 ms 1x<->2x speed switch
constexpr u64 kPauseCycles1x = 0x21181CULL;          // ~64.0 ms pause from 1x read
constexpr u64 kPauseCycles2x = 0x10BD93ULL;          // ~32.4 ms pause from 2x read
constexpr u64 kPauseIdleCycles = 0x1DF2ULL;          // ~0.23 ms pause while idle
constexpr u64 kStopSpinningCycles = 13'863'626ULL;   // ~409 ms spindle stop
constexpr u64 kStopIdleCycles = 0x18A6ULL;           // ~0.19 ms stop while stopped
constexpr u64 kInitCycles = 0x40000ULL;              // ~7.7 ms CdlReset warm init
constexpr u64 kReadStartCycles = 0x30000ULL;         // ~5.8 ms read/play lock-on
constexpr usize kSectorUserSize = 2048;
constexpr usize kSectorRawUserSize = 2328;
constexpr usize kSectorWholeSize = 2340;
constexpr u8 kDefaultAtvVolume = 128;
constexpr u8 kMode2Form = 2;
constexpr usize kLocModeOffset = 3;
constexpr usize kLocSubFileOffset = 4;
constexpr usize kLocSubChannelOffset = 5;

enum class CdCommand : u8 {
    Nop = CdlNop,
    SetLoc = CdlSetloc,
    ReadN = CdlReadN,
    Standby = CdlStandby,
    Stop = CdlStop,
    Pause = CdlPause,
    Reset = 0x0A,
    Mute = CdlMute,
    Demute = CdlDemute,
    SetFilter = CdlSetfilter,
    SetMode = CdlSetmode,
    GetLocL = CdlGetlocL,
    SeekL = CdlSeekL,
    SeekP = CdlSeekP,
    ReadS = CdlReadS,
};

constexpr bool IsSeekCommand(u8 raw_command) noexcept {
    const auto command = static_cast<CdCommand>(raw_command);
    return command == CdCommand::SeekL || command == CdCommand::SeekP;
}

struct CdSnapshotPod {
    std::array<u8, kRawSectorSize> raw{};
    std::array<u8, CdDrive::kResultBytes> last_result{};
    std::array<u8, CdDrive::kResultBytes> pending_result{};
    u32 last_result_size = 0;
    u32 pending_result_size = 0;
    i32 last_interrupt = CdlComplete;
    u32 lba = 0;
    u32 head_lba = 0;
    u32 getsector_calls = 0;
    u64 cycle_budget = 0;
    u64 pending_cmd_cycles = 0;
    u64 read_delay_cycles = 0;
    i32 cd_status = 0;
    CdLocation cd_pos{};
    u8 cd_mode = 0;
    u8 cd_com = 0;
    u8 pending_cmd = 0;
    u8 filter_file = 0;
    u8 filter_channel = 0;
    u8 flags = 0;
    u16 pad = 0;
    u32 sync_cb_guest = 0;
    u32 ready_cb_guest = 0;
    u32 read_buffer_guest = 0;
    u32 read_lba = 0;
    i32 read_remaining = 0;
    u32 read_written = 0;
    u32 read_sector_size = 0;
    u32 read_sector_offset = 0;
};

constexpr u8 kCdFlagReading = 0x01U;
constexpr u8 kCdFlagValid = 0x02U;
constexpr u8 kCdFlagHasHeader = 0x04U;
constexpr u8 kCdFlagConsumed = 0x08U;
constexpr u8 kCdFlagMotor = 0x10U;
constexpr u8 kCdFlagLastSpeed2x = 0x20U;
constexpr u8 kCdFlagPendingHasResult = 0x40U;

CallbackAllowlist<CdDrive::CallbackFn>& CdCallbackAllowlist() noexcept {
    static CallbackAllowlist<CdDrive::CallbackFn> s_allowlist;
    return s_allowlist;
}

bool ResolveCdCallback(u32 guest, CdDrive::CallbackFn& out) noexcept {
    return CdCallbackAllowlist().Resolve(guest, out);
}

bool ValidRead(const CdSnapshotPod& pod) noexcept {
    if (pod.read_remaining <= 0) {
        return pod.read_remaining == 0;
    }
    const bool user = pod.read_sector_offset == psx::kXaUserOffset &&
                      (pod.read_sector_size == kSectorUserSize || pod.read_sector_size == kSectorRawUserSize);
    const bool whole = pod.read_sector_offset == kAddressOffset && pod.read_sector_size == kSectorWholeSize;
    const auto sectors = static_cast<u64>(pod.read_remaining) + pod.read_written;
    return (user || whole) && FitsSnapshotRegion(pod.read_buffer_guest, sectors * pod.read_sector_size);
}

bool ValidCdState(const CdSnapshotPod& pod) noexcept {
    CdDrive::CallbackFn sync_cb = nullptr;
    CdDrive::CallbackFn ready_cb = nullptr;
    return pod.last_result_size <= CdDrive::kResultBytes && pod.pending_result_size <= CdDrive::kResultBytes &&
           ResolveCdCallback(pod.sync_cb_guest, sync_cb) && ResolveCdCallback(pod.ready_cb_guest, ready_cb) &&
           ValidRead(pod);
}

bool DecodeCdState(std::span<const u8> data, CdSnapshotPod& pod) noexcept {
    if (data.size() != CdDrive::SnapshotSize()) {
        return false;
    }
    psx::compat::MemoryCopy(&pod, data.data(), sizeof(pod));
    return ValidCdState(pod);
}

class KernelCdEventSink final : public IEventSink {
public:
    void Raise(u32 desc, u32 spec) override { PsxBackend_KernelRaise(desc, spec); }
};

KernelCdEventSink s_cd_kernel_events;

CdDrive& ActiveCd() {
    Console* console = ActiveConsole();
    console->cd.SetXaDecoder(&console->xa);
    return console->cd;
}

} // namespace

u32 CdDrive::PosToLba(const CdLocation& pos) noexcept {
    const u32 minute = FromBcd(pos.minute);
    const u32 second = FromBcd(pos.second);
    const u32 sector = FromBcd(pos.sector);
    const u32 frames = (((minute * psx::kSecondsPerMinute) + second) * psx::kFramesPerSecond) + sector;
    return frames >= kLeadInFrames ? (frames - kLeadInFrames) : 0U;
}

void CdDrive::Reset() {
    IDiscSource* saved_source = m_source;
    XaDecoder* saved_xa = m_xa;
    IEventSink* const saved_sink = m_event_sink;
    const bool saved_fast = m_fast_load;
    const bool saved_asset_cache = m_asset_cache_enabled;
    const bool saved_deterministic = m_deterministic_mode;
    const u64 saved_epoch = m_disc_asset_epoch;
    *this = CdDrive{};
    m_source = saved_source;
    m_xa = saved_xa;
    m_event_sink = saved_sink;
    m_fast_load = saved_fast;
    m_asset_cache_enabled = saved_asset_cache;
    m_deterministic_mode = saved_deterministic;
    m_disc_asset_epoch = saved_epoch;
    CD_debug = 0;
    SyncToPsyqGlobals();
}

u64 CdDrive::SeekCycles(u32 from_lba, u32 to_lba) noexcept {
    const u64 delta = from_lba > to_lba ? static_cast<u64>(from_lba - to_lba) : static_cast<u64>(to_lba - from_lba);
    if (delta == 0U) {
        return kSeekMinCycles;
    }
    const u64 clamped = std::min(delta, kDiscSectors);
    return kSeekBaseCycles + ((clamped * kSeekFullStrokeCycles) / kDiscSectors);
}

u64 CdDrive::CyclesPerVBlank(bool is_pal) noexcept {
    return is_pal ? kCyclesPerVBlankPal : kCyclesPerVBlankNtsc;
}

u64 CdDrive::SectorCycles(bool double_speed) noexcept {
    return double_speed ? kSectorCycles2x : kSectorCycles1x;
}

u64 CdDrive::ReadStartOverheadCycles() noexcept {
    return kFirstResponseCycles + kReadStartCycles;
}

u64 CdDrive::StreamStopCycles() noexcept {
    return kSectorCycles2x + (2U * kFirstResponseCycles) + kPauseCycles2x;
}

void CdDrive::CompletePendingCommandNow() {
    if (m_pending_cmd_cycles > 0U) {
        CompletePendingCommand();
    }
}

u64 CdDrive::CurrentSectorCycles() const noexcept {
    return (m_mode & CdlModeSpeed) != 0U ? kSectorCycles2x : kSectorCycles1x;
}

u8 CdDrive::BuildStatusByte() const noexcept {
    int stat = m_motor ? CdlStatStandby : 0;
    if (m_reading || m_read_remaining > 0) {
        stat |= CdlStatRead;
    }
    if (m_pending_cmd_cycles > 0U && IsSeekCommand(m_pending_cmd)) {
        stat |= CdlStatSeek;
    }
    stat |= (m_status & CdlStatError);
    return static_cast<u8>(stat);
}

void CdDrive::AttachDisc(IDiscSource& source) {
    Reset();
    ++m_disc_asset_epoch;
    m_source = &source;
    m_motor = true;
    m_last_speed_2x = true;
    m_status = CdlStatStandby;
    SyncToPsyqGlobals();
}

void CdDrive::RegisterAllowedCallback(CallbackFn cb) noexcept {
    CdCallbackAllowlist().Register(cb);
}

void CdDrive::SyncFromPsyqGlobals() noexcept {
    RegisterAllowedCallback(CD_cbsync);
    RegisterAllowedCallback(CD_cbready);
    m_cbsync = CD_cbsync;
    m_cbready = CD_cbready;
    m_status = CD_status;
    m_pos = {CD_pos.minute, CD_pos.second, CD_pos.sector, CD_pos.track};
    m_mode = CD_mode;
}

void CdDrive::SyncToPsyqGlobals() const noexcept {
    CD_cbsync = m_cbsync;
    CD_cbready = m_cbready;
    CD_status = static_cast<u8>(m_status);
    CD_pos = CdlLOC{m_pos.minute, m_pos.second, m_pos.sector, m_pos.track};
    CD_mode = m_mode;
    CD_com = m_com;
}

void CdDrive::InitInterrupts() noexcept {
    m_cbready = nullptr;
    m_cbsync = nullptr;
    m_status = 0;
}

void CdDrive::CacheResult(const u8* result, usize size, int interrupt) {
    m_last_result.fill(0);
    size = std::min(size, m_last_result.size());
    psx::compat::MemoryCopy(m_last_result.data(), result, size);
    m_last_result_size = size;
    m_last_interrupt = interrupt;
}

void CdDrive::CopyLastResult(u8* result, usize size) const {
    if (result != nullptr) {
        psx::compat::MemoryCopy(result, m_last_result.data(), std::min(size, m_last_result.size()));
    }
}

void CdDrive::StatusResult(u8* result, int interrupt) {
    std::array<u8, kResultBytes> status{};
    status[0] = static_cast<u8>(m_status);
    CacheResult(status.data(), kStatusResultBytes, interrupt);
    if (result != nullptr) {
        psx::compat::MemoryCopy(result, status.data(), kStatusResultBytes);
    }
}

bool CdDrive::IsAdpcm() const noexcept {
    const u8 submode = m_raw[psx::kXaSubmodeOffset];
    return (m_mode & CdlModeRT) != 0 && (submode & psx::kXaSubmodeAudio) != 0 && (submode & kSubmodeRealtime) != 0;
}

bool CdDrive::PassesFilter() const noexcept {
    return (m_mode & CdlModeSF) == 0 ||
           (m_raw[psx::kXaFileOffset] == m_filter_file && m_raw[psx::kXaChannelOffset] == m_filter_channel);
}

void CdDrive::FlushAudioBuffers() const {
    if (m_xa != nullptr) {
        m_xa->FlushStream();
    }
}

void CdDrive::CancelPendingCommand() noexcept {
    m_pending_cmd_cycles = 0;
    m_pending_cmd = 0;
    m_pending_has_result = false;
    m_pending_result_size = 0;
    m_status &= ~CdlStatSeek;
}

void CdDrive::SchedulePendingCommand(u8 command, u64 delay_cycles, const u8* result_bytes, usize result_size) {
    m_pending_cmd = command;
    m_pending_cmd_cycles = delay_cycles;
    m_pending_result.fill(0);
    if (result_bytes != nullptr && result_size > 0U) {
        const usize clamped = std::min(result_size, m_pending_result.size());
        psx::compat::MemoryCopy(m_pending_result.data(), result_bytes, clamped);
        m_pending_result_size = clamped;
        m_pending_has_result = true;
    } else {
        m_pending_result_size = 0;
        m_pending_has_result = false;
    }
    m_last_interrupt = CdlNoIntr;
}

void CdDrive::NotifySyncComplete() {
    if (m_cbsync != nullptr) {
        m_cbsync(static_cast<unsigned char>(m_last_interrupt), m_last_result.data());
    }
    if (m_event_sink != nullptr) {
        m_event_sink->Raise(HwCdRom, EvSpTRAP);
    }
}

void CdDrive::CompletePendingCommand() {
    const bool seek = IsSeekCommand(m_pending_cmd);
    const bool has_result = m_pending_has_result;
    const std::array<u8, kResultBytes> saved = m_pending_result;
    const usize saved_size = m_pending_result_size;
    CancelPendingCommand();

    if (seek) {
        m_head_lba = m_lba;
    }
    m_status = BuildStatusByte();
    if (has_result) {
        CacheResult(saved.data(), saved_size, CdlComplete);
    } else {
        StatusResult(nullptr, CdlComplete);
    }
    NotifySyncComplete();
}

u64 CdDrive::ComputeReadStartupDelay(u32 target_lba, bool is_2x) const noexcept {
    u64 delay = kFirstResponseCycles + kReadStartCycles;
    if (!m_motor) {
        delay += kSpinUpCycles;
    }
    if (target_lba != m_head_lba) {
        delay += SeekCycles(m_head_lba, target_lba);
    }
    if (is_2x != m_last_speed_2x) {
        delay += kSpeedSwitchCycles;
    }
    return delay;
}

bool CdDrive::DrainReadDelay(u64& cycles, u32 target_lba) noexcept {
    if (m_read_delay_cycles == 0U) {
        return true;
    }
    if (cycles < m_read_delay_cycles) {
        m_read_delay_cycles -= cycles;
        return false;
    }
    cycles -= m_read_delay_cycles;
    m_read_delay_cycles = 0;
    m_head_lba = target_lba;
    return true;
}

void CdDrive::FinishOrSchedule(u8 raw_command, u64 delay_cycles, u8* result) {
    const bool bypass_latency = m_fast_load && (m_mode & CdlModeRT) == 0U;
    if (bypass_latency) {
        m_status = BuildStatusByte();
        StatusResult(result, CdlComplete);
        return;
    }
    SchedulePendingCommand(raw_command, delay_cycles, nullptr, 0U);
    m_status = BuildStatusByte();
    StatusResult(result, CdlNoIntr);
}

void CdDrive::StartReading() {
    CancelPendingCommand();
    m_read_remaining = 0;
    const u32 target_lba = PosToLba(m_pos);
    const bool is_2x = (m_mode & CdlModeSpeed) != 0U;
    const bool bypass = m_fast_load && (m_mode & CdlModeRT) == 0U;
    const u64 delay = bypass ? 0ULL : ComputeReadStartupDelay(target_lba, is_2x);
    m_motor = true;
    m_last_speed_2x = is_2x;
    m_lba = target_lba;
    if (delay == 0U) {
        m_head_lba = target_lba;
    }
    m_read_delay_cycles = delay;
    m_cycle_budget = 0;
    m_valid = false;
    m_consumed = false;
    m_getsector_calls = 0;
    m_reading = true;
    m_status = BuildStatusByte();
    if ((m_mode & CdlModeRT) != 0) {
        FlushAudioBuffers();
    }
}

void CdDrive::StopReading() {
    m_reading = false;
    m_read_remaining = 0;
    m_valid = false;
    m_consumed = false;
    m_cycle_budget = 0;
    m_read_delay_cycles = 0;
    m_status = BuildStatusByte();
    FlushAudioBuffers();
}

void CdDrive::SeekToPosition() {
    m_reading = false;
    m_read_remaining = 0;
    m_valid = false;
    m_consumed = false;
    m_getsector_calls = 0;
    m_cycle_budget = 0;
    m_read_delay_cycles = 0;
    m_lba = PosToLba(m_pos);
    m_has_header = m_source != nullptr && m_source->ReadSector(m_lba, m_raw.data());
}

void CdDrive::GetLocLResult(u8* result) {
    std::array<u8, kResultBytes> loc{};
    if (m_has_header) {
        psx::compat::MemoryCopy(loc.data(), m_raw.data() + kAddressOffset, kResultBytes);
    } else {
        const u32 frames = m_lba + kLeadInFrames;
        loc[0] = ToBcd(frames / (psx::kSecondsPerMinute * psx::kFramesPerSecond));
        loc[1] = ToBcd((frames / psx::kFramesPerSecond) % psx::kSecondsPerMinute);
        loc[2] = ToBcd(frames % psx::kFramesPerSecond);
        loc[kLocModeOffset] = kMode2Form;
        loc[kLocSubFileOffset] = m_filter_file;
        loc[kLocSubChannelOffset] = m_filter_channel;
    }
    CacheResult(loc.data(), kResultBytes, CdlComplete);
    if (result != nullptr) {
        psx::compat::MemoryCopy(result, loc.data(), kResultBytes);
    }
}

bool CdDrive::LoadSector() {
    if (m_source == nullptr || !m_source->ReadSector(m_lba, m_raw.data())) {
        return false;
    }
    m_valid = true;
    m_has_header = true;
    m_consumed = false;
    m_getsector_calls = 0;
    return true;
}

bool CdDrive::StepSector() {
    if (!m_valid && !LoadSector()) {
        m_status |= CdlStatError;
        m_cycle_budget = 0;
        return false;
    }
    m_cycle_budget -= CurrentSectorCycles();
    if (IsAdpcm()) {
        if (PassesFilter() && m_xa != nullptr && m_source != nullptr) {
            m_xa->DecodeSector(m_raw.data(), m_source->XaPcm(m_lba, m_raw));
        }
        m_valid = false;
        ++m_lba;
        m_head_lba = m_lba;
        return true;
    }
    const bool rt_stream = (m_mode & CdlModeRT) != 0U;
    if (m_cbready != nullptr) {
        std::array<u8, kResultBytes> result{};
        result[0] = BuildStatusByte();
        m_cbready(static_cast<unsigned char>(CdlDataReady), result.data());
        if (!m_consumed && m_getsector_calls == 0U && !rt_stream) {
            return false;
        }
    } else if (!rt_stream && !m_consumed && m_getsector_calls == 0U) {
        m_cycle_budget = 0;
        return false;
    }
    m_valid = false;
    m_consumed = false;
    m_getsector_calls = 0;
    ++m_lba;
    m_head_lba = m_lba;
    return true;
}

int CdDrive::ApplyParamCommand(u8 raw_command, const u8* param, u8* result) {
    if (param == nullptr) {
        return kParamMissingError;
    }
    CancelPendingCommand();
    const auto command = static_cast<CdCommand>(raw_command);
    if (command == CdCommand::SetLoc) {
        psx::compat::MemoryCopy(&m_pos, param, sizeof(m_pos));
    } else if (command == CdCommand::SetFilter) {
        m_filter_file = param[0];
        m_filter_channel = param[1];
    } else if (command == CdCommand::SetMode) {
        m_mode = *param;
    }
    m_status = BuildStatusByte();
    StatusResult(result, CdlComplete);
    return 0;
}

int CdDrive::ExecuteSeekCommand(u8 raw_command, u8* result) {
    const bool is_2x = (m_mode & CdlModeSpeed) != 0U;
    const bool was_motor = m_motor;
    CancelPendingCommand();
    SeekToPosition();
    m_motor = true;
    u64 delay = kFirstResponseCycles + SeekCycles(m_head_lba, m_lba);
    delay += was_motor ? 0ULL : kSpinUpCycles;
    if (is_2x != m_last_speed_2x) {
        delay += kSpeedSwitchCycles;
        m_last_speed_2x = is_2x;
    }
    if (m_fast_load && (m_mode & CdlModeRT) == 0U) {
        m_head_lba = m_lba;
    }
    FinishOrSchedule(raw_command, delay, result);
    return 0;
}

int CdDrive::ExecuteDelayedCommand(u8 raw_command, u8* result) {
    const auto command = static_cast<CdCommand>(raw_command);
    const bool is_2x = (m_mode & CdlModeSpeed) != 0U;
    const bool was_motor = m_motor;
    const bool was_reading = m_reading || m_read_remaining > 0;
    CancelPendingCommand();

    const u64 active_pause = is_2x ? kPauseCycles2x : kPauseCycles1x;
    u64 delay = kFirstResponseCycles;
    switch (command) {
    case CdCommand::Stop:
        StopReading();
        m_motor = false;
        m_last_speed_2x = false;
        delay += was_motor ? kStopSpinningCycles : kStopIdleCycles;
        break;
    case CdCommand::Pause:
        StopReading();
        delay += was_reading ? active_pause : kPauseIdleCycles;
        break;
    case CdCommand::Reset:
        StopReading();
        m_mode = CdlModeSize1;
        m_motor = true;
        delay += kInitCycles + (was_motor ? 0ULL : kSpinUpCycles);
        break;
    case CdCommand::Standby:
        m_motor = true;
        delay += was_motor ? kPauseIdleCycles : kSpinUpCycles;
        break;
    default:
        break;
    }
    FinishOrSchedule(raw_command, delay, result);
    return 0;
}

int CdDrive::ExecuteCommand(u8 raw_command, const u8* param, u8* result) {
    m_com = raw_command;
    const auto command = static_cast<CdCommand>(raw_command);
    switch (command) {
    case CdCommand::SetLoc:
    case CdCommand::SetFilter:
    case CdCommand::SetMode:
        return ApplyParamCommand(raw_command, param, result);
    case CdCommand::ReadN:
    case CdCommand::ReadS:
        StartReading();
        StatusResult(result, CdlComplete);
        return 0;
    case CdCommand::Stop:
    case CdCommand::Pause:
    case CdCommand::Reset:
    case CdCommand::Standby:
        return ExecuteDelayedCommand(raw_command, result);
    case CdCommand::SeekL:
    case CdCommand::SeekP:
        return ExecuteSeekCommand(raw_command, result);
    case CdCommand::Mute:
    case CdCommand::Demute:
        CancelPendingCommand();
        if (m_xa != nullptr) {
            m_xa->SetMute(command == CdCommand::Mute);
        }
        m_status = BuildStatusByte();
        StatusResult(result, CdlComplete);
        return 0;
    case CdCommand::GetLocL:
        CancelPendingCommand();
        GetLocLResult(result);
        return 0;
    case CdCommand::Nop:
        CancelPendingCommand();
        m_status = BuildStatusByte();
        StatusResult(result, CdlComplete);
        return 0;
    }
    std::fprintf(stderr, "psx: CD command 0x%02X is not served\n", raw_command);
    CancelPendingCommand();
    m_status = BuildStatusByte();
    StatusResult(result, CdlComplete);
    return 0;
}

int CdDrive::ControlWrite(u8 command, const u8* param, u8* result, bool async_ack) {
    const int status = ExecuteCommand(command, param, result);
    if (status != 0) {
        return status;
    }
    if (m_pending_cmd_cycles > 0U) {
        // Two-response command: INT3 ACK has been returned; INT2 (CdlComplete) will fire after
        // the modelled mechanical/controller latency elapses in DeliverSectors().
        return 0;
    }
    if (async_ack && (!m_fast_load || (m_mode & CdlModeRT) != 0U)) {
        SchedulePendingCommand(command, kFirstResponseCycles, m_last_result.data(), m_last_result_size);
        return 0;
    }
    NotifySyncComplete();
    return 0;
}

int CdDrive::Sync(u8* result) const {
    CopyLastResult(result, m_last_result_size);
    return m_last_interrupt;
}

int CdDrive::Ready(u8* result) const {
    if (!m_reading || !m_valid) {
        return CdlNoIntr;
    }
    if (result != nullptr) {
        result[0] = static_cast<u8>(m_status);
    }
    return CdlDataReady;
}

int CdDrive::GetSector(void* destination, int words) {
    if (!m_valid || destination == nullptr || words <= 0) {
        return -1;
    }
    const usize bytes = static_cast<usize>(words) * kWordBytes;
    const usize offset = m_getsector_calls == 0 ? kHeaderGetSize : psx::kXaUserOffset;
    if (bytes > m_raw.size() || offset > m_raw.size() - bytes) {
        return -1;
    }
    psx::compat::MemoryCopy(destination, m_raw.data() + offset, bytes);
    ++m_getsector_calls;
    if (offset == psx::kXaUserOffset) {
        m_consumed = true;
    }
    return 0;
}

int CdDrive::ReadSectors(int sectors, u32* buffer, int mode) {
    return buffer != nullptr ? BeginRead(sectors, buffer, mode) : 0;
}

void CdDrive::ReadForTiming(int sectors, int mode) {
    SyncFromPsyqGlobals();
    BeginRead(sectors, nullptr, mode);
    SyncToPsyqGlobals();
}

int CdDrive::BeginRead(int sectors, u32* buffer, int mode) {
    if (sectors <= 0 || m_source == nullptr) {
        return 0;
    }
    const auto bits = static_cast<u8>(mode & (CdlModeSize0 | CdlModeSize1));
    usize size = kSectorUserSize;
    usize offset = psx::kXaUserOffset;
    if (bits == CdlModeSize1) {
        size = kSectorWholeSize;
        offset = kAddressOffset;
    } else if (bits != 0) {
        size = kSectorRawUserSize;
    }
    CancelPendingCommand();
    m_reading = false;
    m_mode = static_cast<u8>(mode);
    const u32 lba = PosToLba(m_pos);
    const bool is_2x = (m_mode & CdlModeSpeed) != 0U;
    const u64 delay = m_fast_load ? 0ULL : ComputeReadStartupDelay(lba, is_2x);
    m_motor = true;
    m_last_speed_2x = is_2x;
    m_read_buffer = reinterpret_cast<u8*>(buffer);
    m_read_lba = lba;
    m_read_remaining = sectors;
    m_read_written = 0;
    m_read_sector_size = size;
    m_read_sector_offset = offset;
    m_read_delay_cycles = delay;
    m_cycle_budget = 0;
    if (m_fast_load) {
        AdvanceAsyncRead(static_cast<u64>(sectors) * CurrentSectorCycles());
    }
    m_status = BuildStatusByte();
    return 1;
}

void CdDrive::IncludeFileLookup() noexcept {
    // The volume descriptor, path table and file directory each cost one sector.
    // Share the first read's cycle budget so the lookup doesn't round up separately.
    constexpr u64 kLookupSectors = 3;
    if (m_read_remaining > 0) {
        m_read_delay_cycles += kLookupSectors * CurrentSectorCycles();
    }
}

int CdDrive::ReadSync(u8* result) const {
    CopyLastResult(result, m_last_result.size());
    return m_read_remaining;
}

int CdDrive::SetVolume(const CdAtvVolume& volume) const {
    if (m_xa != nullptr) {
        m_xa->SetVolume({.left_to_left = volume.left_to_left,
                         .left_to_right = volume.left_to_right,
                         .right_to_right = volume.right_to_right,
                         .right_to_left = volume.right_to_left});
    }
    return 0;
}

void CdDrive::AdvanceAsyncRead(u64 cycles) {
    if (m_read_remaining <= 0 || m_source == nullptr) {
        m_read_remaining = 0;
        return;
    }
    if (!DrainReadDelay(cycles, m_read_lba)) {
        return;
    }
    const u64 sector_cycles = CurrentSectorCycles();
    const u64 max_budget =
        m_fast_load ? (static_cast<u64>(m_read_remaining) * sector_cycles) : (kMaxBudgetSectors * sector_cycles);
    m_cycle_budget = std::min(m_cycle_budget + cycles, max_budget);
    std::array<u8, kRawSectorSize> scratch{};
    while (m_read_remaining > 0 && m_cycle_budget >= sector_cycles) {
        m_cycle_budget -= sector_cycles;
        const std::span<const u8> view = m_source->SectorView(m_read_lba, scratch);
        if (view.empty() || m_read_sector_offset > view.size() ||
            m_read_sector_size > view.size() - m_read_sector_offset) {
            m_read_remaining = 0;
            m_status |= CdlStatError;
            break;
        }
        if (m_read_buffer != nullptr) {
            const usize dst_offset = m_read_written * m_read_sector_size;
            psx::compat::MemoryCopy(m_read_buffer + dst_offset, view.data() + m_read_sector_offset, m_read_sector_size);
        }
        ++m_read_lba;
        m_head_lba = m_read_lba;
        ++m_read_written;
        --m_read_remaining;
    }
    if (m_read_remaining == 0) {
        m_cycle_budget = 0;
        m_read_buffer = nullptr;
        m_status = BuildStatusByte();
        StatusResult(nullptr, CdlComplete);
    }
}

void CdDrive::DeliverFastSectors(usize fast_cap) {
    const u64 sector_cycles = CurrentSectorCycles();
    for (usize i = 0; i < fast_cap && m_reading && (m_mode & CdlModeRT) == 0U; ++i) {
        m_cycle_budget = sector_cycles;
        if (!StepSector()) {
            return;
        }
    }
    m_cycle_budget = 0;
}

void CdDrive::DeliverSectors(usize fast_cap, bool is_pal) {
    u64 cycles = CyclesPerVBlank(is_pal);
    if (m_pending_cmd_cycles > 0U) {
        // XA position queries run alongside the spindle. Charging their ACK time to the
        // stream delays playback completion and shifts the next field encounter.
        const bool blocks_read = !IsReading() || IsSeekCommand(m_pending_cmd);
        const u64 elapsed = std::min(cycles, m_pending_cmd_cycles);
        m_pending_cmd_cycles -= elapsed;
        if (blocks_read) {
            cycles -= elapsed;
        }
        if (m_pending_cmd_cycles == 0U) {
            CompletePendingCommand();
        } else if (blocks_read) {
            return;
        }
    }
    if (m_read_remaining > 0) {
        AdvanceAsyncRead(cycles);
        return;
    }
    if (!m_reading) {
        m_cycle_budget = 0;
        m_read_delay_cycles = 0;
        return;
    }
    if (m_fast_load && (m_mode & CdlModeRT) == 0U) {
        DeliverFastSectors(fast_cap);
        return;
    }
    if (!DrainReadDelay(cycles, m_lba)) {
        return;
    }
    const u64 sector_cycles = CurrentSectorCycles();
    m_cycle_budget = std::min(m_cycle_budget + cycles, kMaxBudgetSectors * sector_cycles);
    while (m_cycle_budget >= sector_cycles && m_reading && StepSector()) {
    }
    if (!m_reading) {
        m_cycle_budget = 0;
        m_read_delay_cycles = 0;
    }
}

usize CdDrive::SnapshotSize() noexcept {
    return sizeof(CdSnapshotPod);
}

bool CdDrive::CaptureSnapshot(std::vector<u8>& out) const {
    const CdSnapshotPod pod{
        .raw = m_raw,
        .last_result = m_last_result,
        .pending_result = m_pending_result,
        .last_result_size = static_cast<u32>(m_last_result_size),
        .pending_result_size = static_cast<u32>(m_pending_result_size),
        .last_interrupt = static_cast<i32>(m_last_interrupt),
        .lba = m_lba,
        .head_lba = m_head_lba,
        .getsector_calls = m_getsector_calls,
        .cycle_budget = m_cycle_budget,
        .pending_cmd_cycles = m_pending_cmd_cycles,
        .read_delay_cycles = m_read_delay_cycles,
        .cd_status = static_cast<i32>(m_status),
        .cd_pos = m_pos,
        .cd_mode = m_mode,
        .cd_com = m_com,
        .pending_cmd = m_pending_cmd,
        .filter_file = m_filter_file,
        .filter_channel = m_filter_channel,
        .flags = static_cast<u8>((m_reading ? kCdFlagReading : 0U) | (m_valid ? kCdFlagValid : 0U) |
                                 (m_has_header ? kCdFlagHasHeader : 0U) | (m_consumed ? kCdFlagConsumed : 0U) |
                                 (m_motor ? kCdFlagMotor : 0U) | (m_last_speed_2x ? kCdFlagLastSpeed2x : 0U) |
                                 (m_pending_has_result ? kCdFlagPendingHasResult : 0U)),
        .sync_cb_guest = PackableGuestAddress(reinterpret_cast<const void*>(reinterpret_cast<uptr>(m_cbsync))),
        .ready_cb_guest = PackableGuestAddress(reinterpret_cast<const void*>(reinterpret_cast<uptr>(m_cbready))),
        .read_buffer_guest = PackableGuestAddress(m_read_buffer),
        .read_lba = m_read_lba,
        .read_remaining = static_cast<i32>(m_read_remaining),
        .read_written = static_cast<u32>(m_read_written),
        .read_sector_size = static_cast<u32>(m_read_sector_size),
        .read_sector_offset = static_cast<u32>(m_read_sector_offset),
    };
    if ((m_cbsync && pod.sync_cb_guest == 0U) || (m_cbready && pod.ready_cb_guest == 0U)) {
        return false;
    }
    out.resize(sizeof(pod));
    psx::compat::MemoryCopy(out.data(), &pod, sizeof(pod));
    return true;
}

bool CdDrive::ValidateSnapshot(std::span<const u8> data) noexcept {
    CdSnapshotPod pod{};
    return DecodeCdState(data, pod);
}

bool CdDrive::RestoreSnapshot(std::span<const u8> data) {
    CdSnapshotPod pod{};
    if (!DecodeCdState(data, pod)) {
        return false;
    }
    m_raw = pod.raw;
    m_last_result = pod.last_result;
    m_pending_result = pod.pending_result;
    m_last_result_size = pod.last_result_size;
    m_pending_result_size = pod.pending_result_size;
    m_last_interrupt = static_cast<int>(pod.last_interrupt);
    m_lba = pod.lba;
    m_head_lba = pod.head_lba;
    m_getsector_calls = pod.getsector_calls;
    m_cycle_budget = pod.cycle_budget;
    m_pending_cmd_cycles = pod.pending_cmd_cycles;
    m_read_delay_cycles = pod.read_delay_cycles;
    m_status = static_cast<int>(pod.cd_status);
    m_pos = pod.cd_pos;
    m_mode = pod.cd_mode;
    m_com = pod.cd_com;
    m_pending_cmd = pod.pending_cmd;
    m_filter_file = pod.filter_file;
    m_filter_channel = pod.filter_channel;
    m_reading = (pod.flags & kCdFlagReading) != 0U;
    m_valid = (pod.flags & kCdFlagValid) != 0U;
    m_has_header = (pod.flags & kCdFlagHasHeader) != 0U;
    m_consumed = (pod.flags & kCdFlagConsumed) != 0U;
    m_motor = (pod.flags & kCdFlagMotor) != 0U;
    m_last_speed_2x = (pod.flags & kCdFlagLastSpeed2x) != 0U;
    m_pending_has_result = (pod.flags & kCdFlagPendingHasResult) != 0U;
    (void)ResolveCdCallback(pod.sync_cb_guest, m_cbsync);
    (void)ResolveCdCallback(pod.ready_cb_guest, m_cbready);
    m_read_buffer = pod.read_buffer_guest != 0U ? HostPointer(pod.read_buffer_guest) : nullptr;
    m_read_lba = pod.read_lba;
    m_read_remaining = static_cast<int>(pod.read_remaining);
    m_read_written = pod.read_written;
    m_read_sector_size = pod.read_sector_size;
    m_read_sector_offset = pod.read_sector_offset;
    return true;
}

bool AttachDisc(IDiscSource& source) {
    CdDrive& drive = ActiveCd();
    drive.SetEventSink(&s_cd_kernel_events);
    drive.AttachDisc(source);
    return true;
}

void DetachDisc() {
    ActiveCd().DetachDisc();
}

IDiscSource* AttachedDisc() {
    return ActiveCd().AttachedDisc();
}

void DeliverCdSectors() {
    CdDrive& drive = ActiveCd();
    drive.SyncFromPsyqGlobals();
    const usize fast_cap = (drive.FastLoadEnabled() && ActiveConsole()->events.PendingVBlanks() <= 1)
                               ? CdDrive::kFastLoadSectorsPerFrame
                               : 0U;
    drive.DeliverSectors(fast_cap, ActiveConsole()->events.IsPal());
    drive.SyncToPsyqGlobals();
}

void SetFastCdLoad(bool enabled) {
    ActiveCd().SetFastLoad(enabled);
}

bool IsFastCdLoadEnabled() {
    return ActiveCd().FastLoadEnabled();
}

void SetAssetCacheEnabled(bool enabled) {
    ActiveCd().SetAssetCacheEnabled(enabled);
}

bool IsAssetCacheEnabled() noexcept {
    return HasActiveConsole() && ActiveCd().AssetCacheEnabled();
}

void SetDeterministicMode(bool enabled) {
    ActiveCd().SetDeterministicMode(enabled);
}

bool IsDeterministicMode() noexcept {
    return HasActiveConsole() && ActiveCd().DeterministicMode();
}

void BumpDiscAssetEpoch() {
    ActiveCd().BumpDiscAssetEpoch();
}

u64 DiscAssetEpoch() noexcept {
    return HasActiveConsole() ? ActiveCd().DiscAssetEpoch() : 0ULL;
}

bool CdDrive::IsDataLoading() const noexcept {
    return IsReading() && (m_mode & CdlModeRT) == 0U;
}

bool CaptureCdSnapshot(std::vector<u8>& out) {
    CdDrive& drive = ActiveCd();
    drive.SyncFromPsyqGlobals();
    // Per-tick observations also cover transient boot reads into host scratch.
    // A machine save additionally requires a restorable destination.
    return drive.CaptureSnapshot(out) && CdDrive::ValidateSnapshot(out);
}

bool RestoreCdSnapshot(std::span<const u8> data) {
    CdDrive& drive = ActiveCd();
    if (!drive.RestoreSnapshot(data)) {
        return false;
    }
    drive.SyncToPsyqGlobals();
    return true;
}

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {
int CdGetSector(void* madr, int size) {
    return psx::ActiveCd().GetSector(madr, size) == 0 ? 1 : 0;
}

CdlFILE* CdSearchFile(CdlFILE* fp, char* name) {
    if (fp == nullptr || name == nullptr) {
        return nullptr;
    }
    psx::IDiscSource* source = psx::AttachedDisc();
    const auto file = source != nullptr ? source->Find(name) : std::nullopt;
    if (!file) {
        return nullptr;
    }
    const u32 frames = file->lba + psx::kLeadInFrames;
    fp->pos = {psx::ToBcd(frames / (psx::kSecondsPerMinute * psx::kFramesPerSecond)),
               psx::ToBcd(frames / psx::kFramesPerSecond % psx::kSecondsPerMinute),
               psx::ToBcd(frames % psx::kFramesPerSecond), 0};
    fp->size = file->size;
    const std::string_view src_name(name);
    const usize copy_len = std::min(src_name.size(), sizeof(fp->name) - 1U);
    std::ranges::copy_n(src_name.data(), static_cast<isize>(copy_len), fp->name);
    fp->name[copy_len] = '\0';
    return fp;
}

int CD_sync(int mode, u8* result) {
    psx::CdDrive& drive = psx::ActiveCd();
    if (mode == 0) {
        while (drive.Sync(result) == CdlNoIntr) {
            if (drive.PendingCommandCycles() == 0U) {
                break;
            }
            if (psx::IsInGameFiber() && drive.PendingCommandCycles() >= psx::kCyclesPerVBlankNtsc) {
                psx::YieldOneVBlank();
            } else {
                drive.SyncFromPsyqGlobals();
                drive.CompletePendingCommandNow();
                drive.SyncToPsyqGlobals();
            }
        }
    }
    return drive.Sync(result);
}

int CD_ready(int mode, u8* result) {
    (void)mode;
    psx::CdDrive& drive = psx::ActiveCd();
    drive.SyncFromPsyqGlobals();
    return drive.Ready(result);
}

int CD_cw(u8 command, u8* param, u8* result, i32 timeout) {
    psx::CdDrive& drive = psx::ActiveCd();
    drive.SetEventSink(&psx::s_cd_kernel_events);
    drive.SyncFromPsyqGlobals();
    const int status = drive.ControlWrite(command, param, result, timeout != 0);
    drive.SyncToPsyqGlobals();
    return status;
}

int CD_getsector(void* destination, int words) {
    return psx::ActiveCd().GetSector(destination, words);
}

int CD_getsector2(void* destination, int words) {
    (void)destination;
    (void)words;
    return 0;
}

int CD_datasync(int mode) {
    (void)mode;
    return 0;
}

void CD_flush(void) {}

void CD_initintr(void) {
    psx::CdDrive& drive = psx::ActiveCd();
    drive.InitInterrupts();
    drive.SyncToPsyqGlobals();
}

int CD_vol(CdlATV* volume) {
    return psx::ActiveCd().SetVolume({.left_to_left = volume->val0,
                                      .left_to_right = volume->val1,
                                      .right_to_right = volume->val2,
                                      .right_to_left = volume->val3});
}

int CD_initvol(void) {
    CdlATV volume = {psx::kDefaultAtvVolume, 0, psx::kDefaultAtvVolume, 0};
    if (PsxBackend_SpuRead(psx::kSPUMainVolumeCurrentLeft) == 0 &&
        PsxBackend_SpuRead(psx::kSPUMainVolumeCurrentRight) == 0) {
        PsxBackend_SpuWrite(psx::kSPUMainVolumeLeft, psx::kSPUUnityVolume);
        PsxBackend_SpuWrite(psx::kSPUMainVolumeRight, psx::kSPUUnityVolume);
    }
    PsxBackend_SpuWrite(psx::kSPUCdVolumeLeft, psx::kSPUUnityVolume);
    PsxBackend_SpuWrite(psx::kSPUCdVolumeRight, psx::kSPUUnityVolume);
    PsxBackend_SpuWrite(psx::kSPUControl, psx::kSPUControlOn);
    return CD_vol(&volume);
}

int CD_init(void) {
    CD_com = 0;
    CD_mode = 0;
    CD_initintr();
    psx::ActiveConsole()->events.ResetCallback();
    CD_cw(static_cast<u8>(psx::CdCommand::Nop), nullptr, nullptr, 0);
    for (const psx::CdCommand cmd : {psx::CdCommand::Reset, psx::CdCommand::Demute}) {
        if (CD_cw(static_cast<u8>(cmd), nullptr, nullptr, 0) != 0 || CD_sync(0, nullptr) != CdlComplete) {
            return -1;
        }
    }
    return 0;
}

int CdInit(void) {
    return CD_init() == 0 && CD_initvol() == 0 ? 1 : 0;
}

int CdRead(int sectors, u32* buffer, int mode) {
    psx::CdDrive& drive = psx::ActiveCd();
    drive.SyncFromPsyqGlobals();
    const int status = drive.ReadSectors(sectors, buffer, mode);
    drive.SyncToPsyqGlobals();
    return status;
}

int CdReadSync(int mode, u8* result) {
    psx::CdDrive& drive = psx::ActiveCd();
    if (mode == 0) {
        while (drive.ReadSync(result) > 0) {
            if (psx::IsInGameFiber()) {
                psx::YieldOneVBlank();
            } else {
                psx::DeliverCdSectors();
            }
        }
    }
    return drive.ReadSync(result);
}
}
// NOLINTEND(readability-identifier-naming)
