#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

namespace bof3::scene {

void SceneHost::PlaySfxCue(u8 cue_id) noexcept {
    constexpr u32 kSfxBasePitch = 0x0C00u;
    constexpr u32 kSfxPitchStep = 0x0120u;
    constexpr i16 kSfxMonoVol = 0x2000;
    constexpr i16 kSfxStereoVol = 0x2400;
    constexpr u16 kSfxDecayAdsr1 = 0x000Fu;
    constexpr u16 kSfxDecayAdsr2 = 0x400Fu;
    constexpr u32 kSfxVoiceChannelCount = 8u;
    ++m_sfx_cue_count;
    m_last_sfx_cue = cue_id;

    if (sdk::SupportsAudio(m_services) && m_services->audio->play_sound != nullptr) {
        const sdk::SoundCue snd{
            .sound_id = static_cast<u64>(cue_id),
            .gain = 0.85f,
            .pitch = 1.0f,
            .pan = 0.0f,
            .position = {0.0f, 0.0f, 0.0f},
            .spatial = false,
        };
        (void)m_services->audio->play_sound(m_services->host, &snd);
        return;
    }

    HydrateDefaultSpuBank();
    audio::VoiceParams vp{};
    vp.start_addr = 0u;
    vp.loop_addr = 0u;
    vp.pitch = static_cast<u16>(kSfxBasePitch + (u32{cue_id} * kSfxPitchStep));
    vp.vol_left = m_mono_sound ? kSfxMonoVol : kSfxStereoVol;
    vp.vol_right = m_mono_sound ? kSfxMonoVol : kSfxStereoVol;
    vp.adsr1 = kSfxDecayAdsr1;
    vp.adsr2 = kSfxDecayAdsr2;
    m_story_audio->spu_synth.KeyOn(static_cast<u32>(cue_id) % kSfxVoiceChannelCount, vp);
}

void SceneHost::SyncAudioMix() noexcept {
    if (!sdk::SupportsAudio(m_services) || m_services->audio->set_volume == nullptr) return;
    (void)m_services->audio->set_volume(m_services->host, 1.0f, 1.0f, 1.0f, m_mono_sound);
}

void SceneHost::PlayTitleMusic() noexcept {
    if (m_content == nullptr || m_content->score_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    const u32 track = m_content->score_media_ids.front();
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

void SceneHost::PlayBattleMusic(u16 encounter_id) noexcept {
    if (m_content == nullptr || m_content->battle_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    if (encounter_id < m_content->battle_media_ids.size()) {
        track = m_content->battle_media_ids[encounter_id];
        if (track == 0u && encounter_id < m_content->battle_packages.size() &&
            m_content->battle_packages[encounter_id].empty()) {
            return;
        }
    }
    if (track == 0u) {
        for (const u32 cand : m_content->battle_media_ids) {
            if (cand != 0u) {
                track = cand;
                break;
            }
        }
    }
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

void SceneHost::PlayVictoryMusic() noexcept {
    if (m_content == nullptr) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    for (usize i = 0u; i < m_content->scores.size() && i < m_content->score_media_ids.size(); ++i) {
        if (m_content->scores[i] == "Music  battle / 1" && m_content->score_media_ids[i] != 0u) {
            track = m_content->score_media_ids[i];
            break;
        }
    }
    if (track == 0u && m_content->battle_media_ids.size() >= 2u) {
        track = m_content->battle_media_ids[1];
    }
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, true);
    m_active_music_track = track;
}

} // namespace bof3::scene
