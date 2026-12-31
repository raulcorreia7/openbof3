#include "compat/kernel/psyq_ext.h"

#include "compat/bus/console.h"
#include "compat/compat_platform.hpp"
#include "compat/kernel/backend.h"
#include "compat/kernel/vsync.h"
#include "compat/psyq/_backend.h"
#include "compat/psyq/libetc.h"
#include "compat/psyq/libgte.h"

#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <span>
#include <string>

// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void _SsSndPause(short access, short seq);
void _SsSndReplay(short access, short seq);
void SsUtSetReverbDepth(short left, short right);
void SeAutoVol(short voice, short start, short end, short time);
void SetAutoVol(short voice);
extern void (*_autovol)(short voice);
extern char _svm_auto_kof_mode;
void PsxBackend_GteLdv0(void* v);
void PsxBackend_GteRtv0(void);
void PsxBackend_GteStsv(void* out);
void PsxBackend_GteStlvnl(void* out);
}

// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)

namespace {
constexpr short kVoiceCount = 24;
constexpr usize kMaxStubs = 32;
constexpr int kMatrixDim = 3;

std::array<psx::StubHit, kMaxStubs> s_stubs{};
usize s_stub_count = 0;

} // namespace

namespace psx {
void Stub(const char* name) {
    for (usize i = 0; i < s_stub_count; ++i) {
        if (s_stubs[i].name == name) {
            ++s_stubs[i].calls;
            return;
        }
    }
    psx::compat::LogDebug("game", "the port does not implement the SDK function \"{}\" yet; the call does nothing",
                          name);
    if (s_stub_count < s_stubs.size()) {
        s_stubs[s_stub_count++] = {name, 1};
    }
}

std::span<const StubHit> StubHits() {
    return {s_stubs.data(), s_stub_count};
}

void ReportStubs() {
    if (s_stub_count == 0) {
        return;
    }
    std::string calls;
    for (usize i = 0; i < s_stub_count; ++i) {
        calls += std::format("{}{} x{}", i == 0 ? "" : ", ", s_stubs[i].name, s_stubs[i].calls);
    }
    psx::compat::LogWarn("game", "{} unimplemented SDK functions were called: {}", s_stub_count, calls);
}

void ResetStubs() noexcept {
    s_stubs.fill({});
    s_stub_count = 0U;
}

bool IsPalVideoMode() {
    return GetVideoMode() != 0;
}

void SetPalVideoMode(bool pal) {
    (void)SetVideoMode(pal ? MODE_PAL : MODE_NTSC);
}

void SetPadBuffer(int port, std::span<const char> buffer) {
    static_assert(kPadBufferSize == static_cast<usize>(PSYZ_PAD_BUF_LEN));
    PsxBackend_PadsSet(port, buffer.data(), static_cast<int>(buffer.size()));
}

} // namespace psx

// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
#if !defined(__MINGW32__)
// MinGW's CRT already supplies an idempotent __main() for C++ static constructors;
// defining a stub here would shadow CRT init and pull this object into Windows tests.
void __main(void) {}
#endif

void StCdInterrupt(void) {
    psx::Stub("StCdInterrupt (video stream ring; the logo movie is played natively)");
}

int PsxBackend_QuitRequested(void) {
    return 0;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 5, 6)))
#endif
// NOLINTNEXTLINE(cert-dcl50-cpp)
void PsxBackend_Log(unsigned int level, const char* file, unsigned int line, const char* func, const char* fmt, ...) {
    constexpr std::array<core::LogLevel, 4> kLevels = {
        core::LogLevel::Debug,
        core::LogLevel::Info,
        core::LogLevel::Warn,
        core::LogLevel::Error,
    };
    const core::LogLevel mapped = level < kLevels.size() ? kLevels[level] : core::LogLevel::Error;
    if (static_cast<u8>(mapped) < static_cast<u8>(core::GetLogLevel())) {
        return;
    }
    constexpr usize kLogBufSize = 1024U;
    std::array<char, kLogBufSize> buf{};
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf.data(), buf.size(), fmt, args);
    va_end(args);
    if (n < 0) {
        buf[0] = '\0';
    }
    const char* safe_file = file != nullptr ? file : "";
    const char* safe_func = func != nullptr ? func : "";
    psx::compat::LogPrint(mapped, "psyz", "[{}:{}][{}] {}", safe_file, line, safe_func, buf.data());
}

i32 PsxBackend_Csqrt(i32 a) {
    return static_cast<i32>(SquareRoot12(a));
}

MATRIX* MulMatrix2(MATRIX* m0, MATRIX* m1) {
    SetRotMatrix(m0);
    for (int j = 0; j < kMatrixDim; ++j) {
        SVECTOR column = {m1->m[0][j], m1->m[1][j], m1->m[2][j], 0};
        PsxBackend_GteLdv0(&column);
        PsxBackend_GteRtv0();
        PsxBackend_GteStsv(&column);
        m1->m[0][j] = column.vx;
        m1->m[1][j] = column.vy;
        m1->m[2][j] = column.vz;
    }
    return m1;
}

VECTOR* ApplyMatrix(MATRIX* m, SVECTOR* v0, VECTOR* v1) {
    SetRotMatrix(m);
    PsxBackend_GteLdv0(v0);
    PsxBackend_GteRtv0();
    PsxBackend_GteStlvnl(v1);
    return v1;
}

VECTOR* ApplyRotMatrix(SVECTOR* v0, VECTOR* v1) {
    PsxBackend_GteLdv0(v0);
    PsxBackend_GteRtv0();
    PsxBackend_GteStlvnl(v1);
    return v1;
}

SVECTOR* ApplyMatrixSV(MATRIX* m, SVECTOR* v0, SVECTOR* v1) {
    SetRotMatrix(m);
    PsxBackend_GteLdv0(v0);
    PsxBackend_GteRtv0();
    PsxBackend_GteStsv(v1);
    return v1;
}

int32_t VectorNormal(VECTOR* v0, VECTOR* v1) {
    SVECTOR out{};
    const psx_long_t sq = VectorNormalS(v0, &out);
    v1->vx = out.vx;
    v1->vy = out.vy;
    v1->vz = out.vz;
    return static_cast<int32_t>(sq);
}

void SsSepPause(short access, short seq) {
    _SsSndPause(access, seq);
}

void SsSepReplay(short access, short seq) {
    _SsSndReplay(access, seq);
}

void SsSetRVol(short left, short right) {
    SsUtSetReverbDepth(left, right);
}

short SsUtAutoVol(short voice, short start_vol, short end_vol, short delta_time) {
    _autovol = SetAutoVol;
    if (voice < 0 || voice >= kVoiceCount) {
        return -1;
    }
    SeAutoVol(voice, start_vol, end_vol, delta_time);
    return 0;
}

void PsxBackend_Srand(unsigned int seed) {
    psx::ActiveConsole()->events.SetRandSeed(seed);
}

int PsxBackend_Rand(void) {
    return psx::ActiveConsole()->events.NextRand();
}

void SsSetAutoKeyOffMode(short mode) {
    _svm_auto_kof_mode = static_cast<char>(mode);
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
