#include "compat/cdrom/cd_xa.h"

#include "compat/bus/console.h"
#include "compat/cdrom/xa_decoder.h"
#include "compat/compat_platform.hpp"
#include "compat/psyq/_backend.h"
#include "compat/spu/audio.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace psx {

void XaReset() {
    psx::DrainSPUWorker();
    ActiveConsole()->xa.Reset();
}

void XaPlay(const u8* raw_sector, std::span<const u8> pcm) {
    psx::DrainSPUWorker();
    ActiveConsole()->xa.DecodeSector(raw_sector, pcm);
}

void XaSetVolume(const XaVolume& volume) {
    psx::DrainSPUWorker();
    ActiveConsole()->xa.SetVolume(volume);
}

void XaSetMute(bool mute) {
    psx::DrainSPUWorker();
    ActiveConsole()->xa.SetMute(mute);
}

usize XaPullSamples(i16* out, usize num_frames) {
    return ActiveConsole()->xa.PullSamples(out, num_frames);
}

} // namespace psx

// NOLINTBEGIN(readability-identifier-naming)
extern "C" usize PsxBackend_CdPullSamples(short* out, usize num_frames) {
    return psx::XaPullSamples(out, num_frames);
}

// NOLINTEND(readability-identifier-naming)
