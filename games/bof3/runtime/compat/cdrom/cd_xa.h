#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace psx {

struct XaVolume;

void XaReset();
void XaPlay(const u8* raw_sector, std::span<const u8> pcm = {});
void XaSetVolume(const XaVolume& volume);
void XaSetMute(bool mute);
usize XaPullSamples(i16* out, usize num_frames);

} // namespace psx
