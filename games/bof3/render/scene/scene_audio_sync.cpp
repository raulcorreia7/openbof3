#include <bof3/extras/studio_hd_reverb.hpp>
#include <bof3/story/ids.hpp>

#include "host_internal.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <sdk/game_api.hpp>

namespace bof3::scene {
namespace {

// Canonical g_BGMTracks selection indices (from retail table at 0x80181EB8, 165 rows).
constexpr usize kBgmTitleIndex = 0x8Du;
constexpr usize kBgmCommu02Index = 0x94u;
constexpr usize kBgmEndingPreludeIndex = 0x96u;
constexpr usize kBgmEndingEpilogueIndex = 0xA0u;
constexpr usize kXaEndingVocalCue = 8u;

// Retail SPU init defaults (SS_REV_TYPE_ROOM + SsUtSetReverbDepth(0x28, 0x28) scaled to 15-bit SPU volume).
constexpr i16 kRetailRoomReverbDepth = 0x2800;
constexpr i16 kSpuDefaultMainVol = 0x3FFFu;
constexpr u8 kHostReverbModeHardware = 1u;
constexpr u8 kHostReverbModeStudioHd = 2u;

[[nodiscard]] extras::AudioCuePriority ClassifySfxPriority(u16 cue_id) noexcept {
    const u8 low = static_cast<u8>(cue_id & 0xFFu);
    const u8 bank = static_cast<u8>((cue_id >> 8u) & 0x0Fu);
    if (bank >= 2u || low == sfx::kVictory || low == sfx::kTitleStart || low == sfx::kChest || low == sfx::kHit ||
        low == sfx::kSpell) {
        return extras::AudioCuePriority::High;
    }
    if (low == sfx::kConfirm || low == sfx::kCancel || low == sfx::kPortal || low == sfx::kRingSwitch) {
        return extras::AudioCuePriority::Normal;
    }
    return extras::AudioCuePriority::Low;
}

[[nodiscard]] f32 GainForSfxPriority(extras::AudioCuePriority priority) noexcept {
    switch (priority) {
    case extras::AudioCuePriority::High:
        return 0.90f;
    case extras::AudioCuePriority::Normal:
        return 0.82f;
    case extras::AudioCuePriority::Low:
        return 0.68f;
    case extras::AudioCuePriority::Cull:
        return 0.0f;
    }
    return 0.82f;
}

[[nodiscard]] u32 FindScoreMediaId(const GameContent& content, StrView target) noexcept {
    const usize count = std::min(content.scores.size(), content.score_media_ids.size());
    for (usize i = 0u; i < count; ++i) {
        if (content.scores[i] == target && content.score_media_ids[i] != 0u) {
            return content.score_media_ids[i];
        }
    }
    return 0u;
}

[[nodiscard]] u32 FindBattlePackageMediaId(const GameContent& content, StrView package_stem) noexcept {
    const usize count = std::min(content.battle_packages.size(), content.battle_media_ids.size());
    for (usize i = 0u; i < count; ++i) {
        if (content.battle_packages[i] == package_stem && content.battle_media_ids[i] != 0u) {
            return content.battle_media_ids[i];
        }
    }
    return 0u;
}

} // namespace

void SceneHost::PlaySfxCue(u16 cue_id) noexcept {
    constexpr u32 kSfxBasePitch = 0x0C00u;
    constexpr u32 kSfxPitchStep = 0x0120u;
    constexpr u32 kSfxMinPitch = 0x0800u;
    constexpr u32 kSfxMaxPitch = 0x2000u;
    constexpr u32 kSfxPitchSlotMask = 0x0Fu;
    constexpr i16 kSfxMonoVol = 0x2000;
    constexpr i16 kSfxStereoVol = 0x2400;
    constexpr u16 kSfxDecayAdsr1 = 0x000Fu;
    constexpr u16 kSfxDecayAdsr2 = 0x400Fu;
    constexpr u32 kSfxVoiceChannelCount = 8u;
    ++m_sfx_cue_count;
    m_last_sfx_cue = cue_id;

    const extras::AudioCuePriority priority = ClassifySfxPriority(cue_id);
    if (priority == extras::AudioCuePriority::Cull) return;

    if (sdk::SupportsAudio(m_services) && m_services->audio->play_sound != nullptr) {
        const sdk::SoundCue snd{
            .sound_id = static_cast<u64>(cue_id),
            .gain = GainForSfxPriority(priority),
            .pitch = 1.0f,
            .pan = 0.0f,
            .position = {0.0f, 0.0f, 0.0f},
            .spatial = false,
        };
        (void)m_services->audio->play_sound(m_services->host, &snd);
        return;
    }

    HydrateDefaultSpuBank();
    const u32 voice = static_cast<u32>(cue_id) % kSfxVoiceChannelCount;
    const u32 pitch =
        std::clamp(kSfxBasePitch + ((u32{cue_id} & kSfxPitchSlotMask) * kSfxPitchStep), kSfxMinPitch, kSfxMaxPitch);
    const bool allow_reverb = ((cue_id & 0xFFu) == sfx::kSpell);
    m_story_audio->spu_synth.SetVoiceReverb(voice, allow_reverb);
    audio::VoiceParams vp{};
    vp.start_addr = 0u;
    vp.loop_addr = 0u;
    vp.pitch = static_cast<u16>(pitch);
    const i16 base_vol = m_mono_sound ? kSfxMonoVol : kSfxStereoVol;
    const i16 scaled_vol = static_cast<i16>(static_cast<f32>(base_vol) * GainForSfxPriority(priority));
    vp.vol_left = scaled_vol;
    vp.vol_right = scaled_vol;
    vp.adsr1 = kSfxDecayAdsr1;
    vp.adsr2 = kSfxDecayAdsr2;
    m_story_audio->spu_synth.KeyOn(voice, vp);
}

void SceneHost::SetStudioMix(bool enabled, bool ducking) noexcept {
    auto& synth = m_story_audio->spu_synth;
    const bool studio_enabled = enabled && !m_enhanced.vanilla_caps;
    const auto quality = studio_enabled ? audio::AudioMixQuality::StudioFloat32 : audio::AudioMixQuality::Hardware16;
    const auto rev_quality = studio_enabled ? audio::ReverbQuality::StudioHd : audio::ReverbQuality::Hardware;
    if (synth.CurrentReverbQuality() != rev_quality) synth.SetReverbQuality(rev_quality);
    synth.SetReverbPreset(audio::ReverbPreset::Room);
    synth.SetReverbMasterEnable(true);
    synth.SetReverbVolume(kRetailRoomReverbDepth, kRetailRoomReverbDepth);
    if (synth.MixQuality() != quality) synth.SetMixQuality(quality);
    synth.SetSfxDuckingEnabled(studio_enabled && ducking);
    SyncAudioMix();
}

void SceneHost::SyncAudioMix() noexcept {
    auto& synth = m_story_audio->spu_synth;
    const bool studio = !m_enhanced.vanilla_caps && (synth.MixQuality() == audio::AudioMixQuality::StudioFloat32);
    synth.SetMainVolume(kSpuDefaultMainVol, kSpuDefaultMainVol);
    sdk::SetAudioMixQuality(m_services, studio ? sdk::kAudioMixQualityStudioFloat32 : sdk::kAudioMixQualityHardware16,
                            studio && synth.SfxDuckingEnabled());
    if (!sdk::SupportsAudio(m_services)) return;
    if (m_services->audio->set_reverb != nullptr) {
        (void)m_services->audio->set_reverb(m_services->host,
                                            studio ? kHostReverbModeStudioHd : kHostReverbModeHardware,
                                            static_cast<u32>(audio::ReverbPreset::Room));
    }
    if (m_services->audio->set_volume != nullptr) {
        (void)m_services->audio->set_volume(m_services->host, 1.0f, 1.0f, 1.0f, m_mono_sound);
    }
}

void SceneHost::PlayTitleMusic() noexcept {
    if (m_content == nullptr || m_content->score_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    if (kBgmTitleIndex < m_content->score_media_ids.size()) {
        track = m_content->score_media_ids[kBgmTitleIndex];
    }
    if (track == 0u) track = FindScoreMediaId(*m_content, "Music  demo / 0");
    if (track == 0u) {
        for (const u32 cand : m_content->score_media_ids) {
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

void SceneHost::PlayBattleMusic(u16 encounter_id) noexcept {
    if (m_content == nullptr || m_content->battle_media_ids.empty()) return;
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    u32 track = 0u;
    const bool adult_era = m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip);
    if (encounter_id == 0u) {
        track = FindBattlePackageMediaId(*m_content, adult_era ? StrView{"battle2"} : StrView{"battle"});
        if (track == 0u) track = FindBattlePackageMediaId(*m_content, "battle");
        if (track == 0u) track = m_content->battle_media_ids[0];
    } else if (encounter_id < m_content->battle_media_ids.size()) {
        track = m_content->battle_media_ids[encounter_id];
        if (track == 0u && encounter_id < m_content->battle_packages.size()) {
            // BATTLE_OPT_KEEP_BGM (bit 6): keep active field score across this encounter.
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
    const bool adult_era = m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip);
    u32 track = 0u;
    if (m_ending_credits_active) {
        if (kXaEndingVocalCue < m_content->xa_media_ids.size() && m_content->xa_media_ids[kXaEndingVocalCue] != 0u) {
            track = m_content->xa_media_ids[kXaEndingVocalCue];
        } else if (kBgmEndingEpilogueIndex < m_content->score_media_ids.size()) {
            track = m_content->score_media_ids[kBgmEndingEpilogueIndex];
        } else if (kBgmEndingPreludeIndex < m_content->score_media_ids.size()) {
            track = m_content->score_media_ids[kBgmEndingPreludeIndex];
        }
    }
    if (track == 0u) {
        track = FindScoreMediaId(*m_content, adult_era ? StrView{"Music  battle2 / 1"} : StrView{"Music  battle / 1"});
    }
    if (track == 0u) track = FindScoreMediaId(*m_content, "Music  battle / 1");
    if (track == 0u) {
        // In sorted MediaCatalog order, sequence slot 1 (victory fanfare) immediately follows slot 0 (battle theme).
        const u32 battle_slot0 =
            FindBattlePackageMediaId(*m_content, adult_era ? StrView{"battle2"} : StrView{"battle"});
        if (battle_slot0 != 0u) {
            track = battle_slot0 + 1u;
        } else if (const u32 child_slot0 = FindBattlePackageMediaId(*m_content, "battle"); child_slot0 != 0u) {
            track = child_slot0 + 1u;
        }
    }
    if (track == 0u && m_content->battle_media_ids.size() >= 2u) {
        track = m_content->battle_media_ids[1];
    }
    (void)kBgmCommu02Index;
    if (track == 0u || track == m_active_music_track) return;
    (void)m_services->audio->play_music(m_services->host, track, 1.0f, !m_ending_credits_active);
    m_active_music_track = track;
}

} // namespace bof3::scene
