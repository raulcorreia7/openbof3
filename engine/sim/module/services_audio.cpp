#include "game_host_services_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace sim {

namespace {

using namespace internal;

constexpr usize kMaxAudioBankBytes = 64u * 1024u * 1024u;
constexpr usize kMaxPCMFramesPerCall = 192000u;
constexpr f32 kMinSoundPitch = 0.1f;
constexpr f32 kMaxSoundPitch = 8.0f;

template <typename FillFn>
[[nodiscard]] bool PushAudioCmd(void* host, AudioCommand::Kind kind, FillFn&& fill) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge) return false;
    try {
        AudioCommand cmd{};
        cmd.kind = kind;
        fill(cmd);
        bridge->frame.audio_commands.push_back(cmd);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

bool GameHost::CbLoadBank(void* host, u64 bank_id, const u8* data, usize size) noexcept {
    auto* bridge = FindActiveBridge(host, false);
    if (!bridge || bank_id == 0u || !data || size == 0u || size > kMaxAudioBankBytes) return false;
    try {
        AudioBankUpload bank{};
        bank.bank_id = bank_id;
        bank.bytes.resize(size);
        std::memcpy(bank.bytes.data(), data, size);
        bridge->frame.audio_banks.push_back(std::move(bank));
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbPlayMusic(void* host, u64 track_id, f32 gain, bool loop) noexcept {
    if (!std::isfinite(gain)) return false;
    return PushAudioCmd(host, AudioCommand::Kind::PlayMusic, [&](AudioCommand& cmd) {
        cmd.id = track_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
        cmd.loop = loop;
    });
}

bool GameHost::CbStopMusic(void* host, u32 fade_ms) noexcept {
    return PushAudioCmd(host, AudioCommand::Kind::StopMusic, [&](AudioCommand& cmd) { cmd.param = fade_ms; });
}

bool GameHost::CbPlaySound(void* host, const contract::SoundCue* sound) noexcept {
    if (!sound || !std::isfinite(sound->gain) || !std::isfinite(sound->pitch) || !std::isfinite(sound->pan) ||
        !FiniteVec3(sound->position)) {
        return false;
    }
    return PushAudioCmd(host, AudioCommand::Kind::PlaySound, [&](AudioCommand& cmd) {
        cmd.id = sound->sound_id;
        cmd.gain = std::clamp(sound->gain, 0.0f, 2.0f);
        cmd.pitch = std::clamp(sound->pitch, kMinSoundPitch, kMaxSoundPitch);
        cmd.pan = std::clamp(sound->pan, -1.0f, 1.0f);
        cmd.position = ToVec3(sound->position);
        cmd.spatial = sound->spatial;
    });
}

bool GameHost::CbPlayVoice(void* host, u64 stream_id, f32 gain) noexcept {
    if (!std::isfinite(gain)) return false;
    return PushAudioCmd(host, AudioCommand::Kind::PlayVoice, [&](AudioCommand& cmd) {
        cmd.id = stream_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
    });
}

bool GameHost::CbSetReverb(void* host, u8 mode, u32 preset) noexcept {
    return PushAudioCmd(host, AudioCommand::Kind::SetReverb, [&](AudioCommand& cmd) {
        cmd.mode = mode;
        cmd.param = preset;
    });
}

bool GameHost::CbSetVolume(void* host, f32 master, f32 music, f32 sfx, bool mono) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || !std::isfinite(master) || !std::isfinite(music) || !std::isfinite(sfx)) return false;
    bridge->frame.audio_mix.master = std::clamp(master, 0.0f, 2.0f);
    bridge->frame.audio_mix.music = std::clamp(music, 0.0f, 2.0f);
    bridge->frame.audio_mix.sfx = std::clamp(sfx, 0.0f, 2.0f);
    bridge->frame.audio_mix.mono = mono;
    return true;
}

bool GameHost::CbSubmitPCM(void* host, const i16* stereo, usize frame_count, u32 sample_rate) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge || sample_rate == 0u || frame_count > kMaxPCMFramesPerCall || (frame_count > 0u && !stereo)) {
        return false;
    }
    try {
        const usize sample_count = frame_count * 2u;
        const usize start = bridge->frame.pcm_buffer.size();
        bridge->frame.pcm_buffer.resize(start + sample_count);
        if (sample_count > 0u) std::memcpy(bridge->frame.pcm_buffer.data() + start, stereo, sample_count * sizeof(i16));
        bridge->frame.pcm_sample_rate = sample_rate;
        return true;
    } catch (...) {
        return false;
    }
}

bool GameHost::CbSetVoiceParams(void* host, u64 voice_id, f32 gain, f32 pitch, f32 pan,
                                const contract::Float3* position, bool spatial) noexcept {
    if (voice_id == 0u || !std::isfinite(gain) || !std::isfinite(pitch) || !std::isfinite(pan) ||
        (position && !FiniteVec3(*position))) {
        return false;
    }
    return PushAudioCmd(host, AudioCommand::Kind::SetVoiceParams, [&](AudioCommand& cmd) {
        cmd.id = voice_id;
        cmd.gain = std::clamp(gain, 0.0f, 2.0f);
        cmd.pitch = std::clamp(pitch, kMinSoundPitch, kMaxSoundPitch);
        cmd.pan = std::clamp(pan, -1.0f, 1.0f);
        cmd.position = position ? ToVec3(*position) : Vec3{0.0f};
        cmd.spatial = spatial;
    });
}

bool GameHost::CbAttachSynth(void* host, cstr name, contract::AudioSynthFn fn, void* user_data) noexcept {
    auto* bridge = FindActiveBridge(host, false);
    if (!bridge || !name || name[0] == '\0' || !fn) return false;
    try {
        bridge->frame.audio_synths.push_back({Str{name}, fn, user_data});
        return true;
    } catch (...) {
        return false;
    }
}

namespace internal {

void CbSetMixQuality(void* host, u8 quality, u8 sfx_ducking) noexcept {
    auto* bridge = FindActiveBridge(host);
    if (!bridge) return;
    bridge->frame.audio_mix_quality = quality;
    bridge->frame.audio_sfx_ducking = sfx_ducking;
}

} // namespace internal

} // namespace sim
