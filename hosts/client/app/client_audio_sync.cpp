#include <engine/client/render/visual_fx.hpp>
#include <engine/client/ui/ui_viewmodel.hpp>
#include <engine/core/hash.hpp>

#include "client.hpp"
#include "client_replay.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <charconv>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace client {

using namespace core;
using namespace sim;

// Defined in client_replay.cpp to record raw inputs before overlay forwarding and keep HUD live on --capture-only.
void RecordClientReplayInput(const Client& client, const sim::InputSnapshot& input);
[[nodiscard]] bool SyncClientBridgeHudFromHost(const sim::GameHost& host, sim::HostBridge& bridge);

namespace {

constexpr u32 kCaptureDefaultSampleRate = 48000u;
constexpr u32 kCaptureChannels = 2u;
constexpr f32 kCaptureLoopMusicGain = 0.275f;
constexpr f32 kCaptureOneShotMusicGain = 0.55f;
constexpr f32 kCaptureI16Scale = 32767.0f;
constexpr usize kCaptureErrBufBytes = 512u;

// Deterministic per-client audio synthesizer used strictly when --pcm-out is open so
// synthesized stereo PCM frames (BGM, SFX, voices, and muted hardware synths) are captured every tick.
struct PcmCaptureSynth {
    using OpenAudioFn = void* (*)(cstr, usize*, char*, usize);
    using GetClipFn = bool (*)(void*, usize, u32*, u32*, const f32**, usize*);
    using CloseAudioFn = void (*)(void*);
    using OpenMediaFn = void* (*)(cstr, usize*, u32*, char*, usize);
    using CloseMediaFn = void (*)(void*);
    using SelectMediaFn = void* (*)(void*, u32, char*, usize);
    using TrackInfoFn = bool (*)(void*, u32*, u32*, const f32**, usize*, usize*, f32*, bool*);
    using ReleaseTrackFn = void (*)(void*);

    SoundWorld sound_world;
    void* media_catalog = nullptr;
    CloseMediaFn close_media_fn = nullptr;
    SelectMediaFn select_media_fn = nullptr;
    TrackInfoFn track_info_fn = nullptr;
    ReleaseTrackFn release_track_fn = nullptr;
    const AudioClip* startup_clip = nullptr;
    usize score_cursor = 0u;
    std::shared_ptr<platform::os::DynLib> adapter_pin;
    std::vector<AudioClip> clips;
    std::vector<f32> float_scratch;
    std::vector<i16> pcm_scratch;
    AudioClip active_score_clip{};
    Str attached_synth_name;
    ankerl::unordered_dense::map<u64, AudioClip> bank_clips;
    ankerl::unordered_dense::map<u64, VoiceHandle> voice_handles;
    u32 sample_rate = kCaptureDefaultSampleRate;
    u32 loaded_score_id = 0u;
    f32 music_gain = 1.0f;
    Opt<u32> requested_score{};
    bool score_loop = true;

    explicit PcmCaptureSynth(u32 rate)
        : sound_world(rate > 0u ? rate : kCaptureDefaultSampleRate, kCaptureChannels),
          sample_rate(rate > 0u ? rate : kCaptureDefaultSampleRate) {
        (void)sound_world.AttachSynthBus(
            {ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode), "pcm_capture_playlist", this, &MixScore}, 1.0f,
            client::SynthRole::Music);
    }

    ~PcmCaptureSynth() {
        (void)sound_world.DetachSynthNode();
        if (media_catalog != nullptr && close_media_fn != nullptr) {
            close_media_fn(media_catalog);
            media_catalog = nullptr;
        }
    }

    static void MixScore(void* user, f32* output, u32 count, u32 channels, u32) {
        if (channels != kCaptureChannels || user == nullptr || output == nullptr) return;
        auto& self = *static_cast<PcmCaptureSynth*>(user);
        const AudioClip* clip = nullptr;
        bool loop = self.score_loop;
        if (!self.requested_score.has_value()) {
            clip = self.startup_clip;
            loop = true;
        } else if (*self.requested_score != 0u && !self.active_score_clip.pcm_interleaved.empty()) {
            clip = &self.active_score_clip;
        }
        if (clip == nullptr || clip->pcm_interleaved.empty()) return;
        const auto& src = clip->pcm_interleaved;
        const usize total_samples = static_cast<usize>(count) * channels;
        const f32 gain = (loop ? kCaptureLoopMusicGain : kCaptureOneShotMusicGain) * self.music_gain;
        for (usize i = 0u; i < total_samples; ++i) {
            if (self.score_cursor >= src.size()) {
                if (!loop) break;
                self.score_cursor = 0u;
            }
            output[i] = gain * src[self.score_cursor++];
        }
    }

    void InitializeFromAdapter(const std::shared_ptr<platform::os::DynLib>& adapter, const Str& source, bool vanilla) {
        sound_world.SetStudioMastering(!vanilla);
        sound_world.SetAudioDucking(!vanilla);
        if (!adapter || !adapter->IsLoaded() || source.empty()) return;
        adapter_pin = adapter;

        const auto open_audio = reinterpret_cast<OpenAudioFn>(adapter->Symbol("engine_adapter_open_audio"));
        const auto get_clip = reinterpret_cast<GetClipFn>(adapter->Symbol("engine_adapter_get_audio_clip"));
        const auto close_audio = reinterpret_cast<CloseAudioFn>(adapter->Symbol("engine_adapter_close_audio"));
        if (open_audio && get_clip && close_audio) {
            usize count = 0u;
            char err[kCaptureErrBufBytes]{};
            if (void* audio = open_audio(source.c_str(), &count, err, sizeof(err))) {
                clips.reserve(count);
                for (usize i = 0u; i < count; ++i) {
                    u32 sr = 0u;
                    u32 ch = 0u;
                    const f32* samples = nullptr;
                    usize sample_count = 0u;
                    AudioClip clip{};
                    if (get_clip(audio, i, &sr, &ch, &samples, &sample_count) && samples && sample_count > 0u) {
                        clip.sample_rate = sr;
                        clip.channels = ch;
                        clip.pcm_interleaved.assign(samples, samples + sample_count);
                    }
                    clips.push_back(std::move(clip));
                }
                close_audio(audio);
            }
        }
        if (!clips.empty() && !clips.front().pcm_interleaved.empty()) {
            startup_clip = &clips.front();
        }

        const auto open_media = reinterpret_cast<OpenMediaFn>(adapter->Symbol("engine_adapter_open_media"));
        close_media_fn = reinterpret_cast<CloseMediaFn>(adapter->Symbol("engine_adapter_close_media"));
        select_media_fn = reinterpret_cast<SelectMediaFn>(adapter->Symbol("engine_adapter_select_media"));
        track_info_fn = reinterpret_cast<TrackInfoFn>(adapter->Symbol("engine_adapter_media_track_info"));
        release_track_fn = reinterpret_cast<ReleaseTrackFn>(adapter->Symbol("engine_adapter_release_media_track"));
        if (open_media && close_media_fn && select_media_fn && track_info_fn && release_track_fn) {
            usize name_count = 0u;
            u32 movie_id = 0u;
            char err[kCaptureErrBufBytes]{};
            media_catalog = open_media(source.c_str(), &name_count, &movie_id, err, sizeof(err));
        }
    }

    void SelectScoreSynchronously(Opt<u32> next_score) {
        if (next_score == requested_score) return;
        requested_score = next_score;
        score_cursor = 0u;
        if (!requested_score.has_value() || *requested_score == 0u) {
            active_score_clip = {};
            loaded_score_id = 0u;
            score_loop = true;
            return;
        }
        if (*requested_score == loaded_score_id && !active_score_clip.pcm_interleaved.empty()) return;
        if (media_catalog == nullptr || !select_media_fn || !track_info_fn || !release_track_fn) return;
        char err[kCaptureErrBufBytes]{};
        void* track = select_media_fn(media_catalog, *requested_score, err, sizeof(err));
        if (track == nullptr) return;
        u32 sr = 0u;
        u32 ch = 0u;
        const f32* samples = nullptr;
        usize sample_count = 0u;
        usize frame_count = 0u;
        f32 fps = 0.0f;
        bool loop = true;
        if (track_info_fn(track, &sr, &ch, &samples, &sample_count, &frame_count, &fps, &loop) && samples &&
            sample_count > 0u) {
            active_score_clip.sample_rate = sr;
            active_score_clip.channels = ch;
            active_score_clip.pcm_interleaved.assign(samples, samples + sample_count);
            loaded_score_id = *requested_score;
            score_loop = loop;
        }
        release_track_fn(track);
    }

    void MirrorFrame(const sim::RenderFrameOutput& frame, bool attach_game_synths) {
        for (const auto& bank : frame.audio_banks) {
            if (bank.bank_id == 0u || bank.bytes.empty()) continue;
            if (auto decoded = DecodeAudioMemory(bank.bytes, sound_world.SampleRate(), sound_world.Channels())) {
                bank_clips.insert_or_assign(bank.bank_id, std::move(*decoded));
            }
        }
        if (attach_game_synths) {
            for (const auto& synth : frame.audio_synths) {
                if (synth.fn == nullptr || synth.name.empty()) continue;
                attached_synth_name = synth.name;
                const AudioSynthNode node{ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode),
                                          attached_synth_name.c_str(), synth.user_data, synth.fn};
                (void)sound_world.AttachSynthNode(node);
            }
        }

        Opt<u32> desired_music = frame.background_music;
        for (const auto& cmd : frame.audio_commands) {
            switch (cmd.kind) {
            case sim::AudioCommand::Kind::PlayMusic:
                desired_music = static_cast<u32>(cmd.id);
                break;
            case sim::AudioCommand::Kind::StopMusic:
                desired_music = 0u;
                break;
            case sim::AudioCommand::Kind::PlaySound: {
                const usize idx = static_cast<usize>(cmd.id) + 1u;
                if (idx < clips.size()) {
                    const Vec3 pos = cmd.spatial ? cmd.position : frame.audio_mix.listener_pos;
                    (void)sound_world.PlayClip(&clips[idx], pos, cmd.gain);
                }
                break;
            }
            case sim::AudioCommand::Kind::PlayVoice: {
                const AudioClip* clip = nullptr;
                if (const auto it = bank_clips.find(cmd.id); it != bank_clips.end()) {
                    clip = &it->second;
                } else if (cmd.id < clips.size()) {
                    clip = &clips[static_cast<usize>(cmd.id)];
                }
                if (clip != nullptr) {
                    const Vec3 pos = cmd.spatial ? cmd.position : frame.audio_mix.listener_pos;
                    const VoiceHandle vh = sound_world.PlayVoice(clip, pos, cmd.gain, cmd.loop);
                    if (vh.Valid()) voice_handles.insert_or_assign(cmd.id, vh);
                }
                break;
            }
            case sim::AudioCommand::Kind::SetReverb:
                sound_world.SetReverbEnabled(cmd.mode != 0u);
                break;
            case sim::AudioCommand::Kind::SetVoiceParams: {
                VoiceHandle vh{static_cast<u32>(cmd.id)};
                if (const auto it = voice_handles.find(cmd.id); it != voice_handles.end()) vh = it->second;
                if (vh.Valid()) {
                    (void)sound_world.SetVoiceAutoVol(vh, cmd.gain, 0.0f);
                    (void)sound_world.SetVoicePitchRatio(vh, cmd.pitch);
                    (void)sound_world.SetVoicePan(vh, cmd.pan);
                }
                break;
            }
            }
        }
        for (const auto& trigger : frame.audio_triggers) {
            const usize idx = static_cast<usize>(trigger.sound_id) + 1u;
            if (idx < clips.size()) {
                const Vec3 pos = trigger.spatial ? trigger.world_pos : frame.audio_mix.listener_pos;
                (void)sound_world.PlayClip(&clips[idx], pos, trigger.gain);
            }
        }

        sound_world.SetBusMix(frame.audio_mix.master, frame.audio_mix.sfx, frame.audio_mix.mono);
        music_gain = std::clamp(frame.audio_mix.music, 0.0f, 2.0f);
        (void)sound_world.SetListener(frame.audio_mix.listener_pos, frame.audio_mix.listener_right);
        SelectScoreSynchronously(desired_music);
    }

    Span<const i16> RenderTickPcm(f64 dt) {
        const f64 clamped_dt = (dt > 0.0 && std::isfinite(dt)) ? std::clamp(dt, 1.0 / 1000.0, 0.25) : (1.0 / 60.0);
        const u32 frames =
            std::max<u32>(1u, static_cast<u32>(std::llround(clamped_dt * static_cast<f64>(sample_rate))));
        const usize samples = static_cast<usize>(frames) * kCaptureChannels;
        float_scratch.resize(samples);
        pcm_scratch.resize(samples);
        sound_world.RenderAudioFrames(float_scratch.data(), frames, kCaptureChannels);
        for (usize i = 0u; i < samples; ++i) {
            const f32 clamped = std::clamp(float_scratch[i], -1.0f, 1.0f);
            pcm_scratch[i] = static_cast<i16>(std::llround(clamped * kCaptureI16Scale));
        }
        return Span<const i16>{pcm_scratch.data(), pcm_scratch.size()};
    }
};

struct PcmCaptureRegistry {
    std::mutex mutex{};
    ankerl::unordered_dense::map<const Client*, std::unique_ptr<PcmCaptureSynth>> by_client{};
};

PcmCaptureRegistry& CaptureRegistry() {
    static PcmCaptureRegistry reg{};
    return reg;
}

PcmCaptureSynth& AcquirePcmSynth(const Client& client, const std::shared_ptr<platform::os::DynLib>& adapter,
                                 const Options& options, u32 sample_rate) {
    std::scoped_lock lock{CaptureRegistry().mutex};
    auto& slot = CaptureRegistry().by_client[&client];
    if (!slot) {
        slot = std::make_unique<PcmCaptureSynth>(sample_rate);
        const Str& source = !options.disc.empty() ? options.disc : options.disc_url;
        slot->InitializeFromAdapter(adapter, source, options.vanilla);
    }
    return *slot;
}

void SubmitFramePcm(sim::RenderFrameOutput& frame, Media& media, bool offscreen, bool fast) {
    if (!fast) {
        const auto mode = offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        media.Submit(frame.pcm_buffer, frame, mode, frame.pcm_sample_rate);
    }
    frame.pcm_buffer.clear();
}

void SyncValue(IOverlayHost& host, const UIBindingUpdate& update) {
    using Kind = UIBindingUpdate::Kind;
    switch (update.kind) {
    case Kind::Bool:
        host.SyncTypedBinding(update.key, ui::ViewModelValue::Bool(update.flag));
        break;
    case Kind::Int:
        host.SyncTypedBinding(update.key, ui::ViewModelValue::Int(update.integer));
        break;
    case Kind::Float:
        host.SyncTypedBinding(update.key, ui::ViewModelValue::Float(update.number));
        break;
    case Kind::Text:
        host.SyncTypedBinding(update.key, ui::ViewModelValue::Text(update.text));
        break;
    }
}

void SyncNotifications(IOverlayHost& host, ui::NotificationQueue& queue, std::vector<UINotification>& incoming,
                       f32 dt) {
    if (queue.Tick(dt) == 0u && incoming.empty()) return;
    for (auto& notice : incoming) {
        queue.PushNotification({.severity = static_cast<ui::NotificationSeverity>(notice.severity),
                                .locale_key = std::move(notice.title),
                                .args = {{"body", std::move(notice.body)}},
                                .ttl_seconds = notice.ttl_sec});
    }
    usize index = 0u;
    for (const auto& notice : queue.Items()) {
        const Str prefix = "notifications[" + IntToStr(index++) + "].";
        host.SyncBinding(prefix + "severity", IntToStr(std::to_underlying(notice.severity)));
        host.SyncBinding(prefix + "title", notice.locale_key);
        for (const auto& arg : notice.args) host.SyncBinding(prefix + arg.key, arg.value);
    }
    host.SyncBinding("notifications.size", IntToStr(queue.Size()));
}

// Keep launch overrides for values the menu did not change.
struct MenuPostSettings {
    bool precise_geometry;
    bool fxaa;
    bool reduced_motion;
    bool flash_reduction;

    explicit MenuPostSettings(const settings::ClientSettings& settings)
        : precise_geometry(settings.video.precise_geometry), fxaa(settings.video.FxaaEnabled()),
          reduced_motion(settings.video.reduced_motion), flash_reduction(settings.ui.flash_reduction) {}

    void ApplyChanges(const settings::ClientSettings& settings, const Options& options, Hd2dPostConfig& post) const {
        if (precise_geometry != settings.video.precise_geometry)
            post.precise_geometry = settings.video.precise_geometry;
        if (fxaa != settings.video.FxaaEnabled()) post.fxaa = settings.video.FxaaEnabled();
        if (reduced_motion != settings.video.reduced_motion)
            post.reduced_motion = options.reduced_motion || settings.video.reduced_motion;
        if (flash_reduction != settings.ui.flash_reduction)
            post.flash_reduction = options.flash_reduction || settings.ui.flash_reduction;
    }
};

} // namespace

void ShutdownClientPcmCapture(const Client& client) noexcept {
    try {
        std::scoped_lock lock{CaptureRegistry().mutex};
        CaptureRegistry().by_client.erase(&client);
    } catch (...) {
        return;
    }
}

void Client::SetMenuBackend(bool document_ui_enabled) {
    m_present.document_ui_enabled = document_ui_enabled;
    m_present.settings.ui.menu_backend =
        static_cast<i32>(document_ui_enabled ? settings::MenuBackend::Modern : settings::MenuBackend::Classic);
    if (document_ui_enabled) return;

    std::vector<Str> to_pop;
    for (const auto& entry : m_present.ui_router.Stack().Entries()) {
        if (entry.id != "settings_and_mods") to_pop.push_back(entry.id);
    }
    for (const Str& id : to_pop) (void)m_present.ui_router.PopScreen(id);
}

bool Client::OpenSettings() {
    auto* host = m_present.overlay_host.get();
    if (!host || !host->HasDocumentLoaded("settings_and_mods")) return false;
    if (!m_present.settings_open) m_present.menu_snapshot = m_present.settings;
    m_present.settings_open = true;
    m_present.settings_ui.SetViewport(m_present.spaces.platform_res);
    m_present.settings_ui.SyncViewModel(*host);
    (void)m_present.ui_router.PushScreen("settings_and_mods");
    m_present.ui_router.SyncToHost(*host);
    m_present.haptics.Trigger(HapticCueKind::UiTick);
    return true;
}

bool Client::HandleHostUiAction(const OverlayAction& action) {
    auto* host = m_present.overlay_host.get();
    if (!host) return false;
    if (action.action_id == "field-open-settings" || action.action_id == "title-settings" ||
        action.action_id == "settings.open")
        return OpenSettings();
    const auto& settings = m_present.settings;
    const MenuPostSettings before{settings};
    const auto classic = settings.gameplay.classic_controls;
    const auto swap = settings.gameplay.swap_confirm_cancel;
    const auto res =
        m_present.settings_ui.HandleAction(action, m_present.preview, m_present.compare, m_present.spaces.platform_res);
    if (!res.handled) return false;
    if (res.backend_toggled) SetMenuBackend(res.document_ui_enabled);
    if (res.close_requested) {
        m_present.settings_open = false;
        (void)m_present.ui_router.PopScreen("settings_and_mods");
        if (m_present.preview.Active()) ApplyPreviewAction({.action_id = "preview-discard"});
        SaveMenuChanges();
    }
    if (res.settings_changed) {
        if (classic != settings.gameplay.classic_controls || swap != settings.gameplay.swap_confirm_cancel) {
            SyncInputProfile(ProfileAction::Load);
        }
        m_sim.host.SetPreviewReframing(!m_sim.options.vanilla && !settings.video.camera_lock);
        before.ApplyChanges(settings, m_sim.options, m_services.post_config);
        ApplySettingsBodyClasses();
        SyncViewportForFrame();
    }
    m_present.settings_ui.SyncViewModel(*host);
    m_present.ui_router.SyncToHost(*host);
    m_present.haptics.Trigger(HapticCueKind::UiTick);
    return true;
}

void Client::SyncOverlayCommands(f32 dt) {
    auto& commands = m_sim.bridge.frame.ui_commands;
    if (auto* host = m_present.overlay_host.get(); host && host->IsInitialized()) {
        {
            const u8 glyph_fam = static_cast<u8>(m_present.window.ActiveInputGlyphFamily());
            if (glyph_fam != m_present.last_glyph_family) {
                m_present.last_glyph_family = glyph_fam;
                host->SetInputGlyphFamily(glyph_fam);
                SyncControlHints();
            }
        }
        for (const auto& binding : commands.bindings) SyncValue(*host, binding);
        SyncNotifications(*host, m_present.notifications, commands.notifications, dt);
        if (m_present.document_ui_enabled) {
            for (const auto& screen : commands.hide_screens) {
                if (screen == "settings_and_mods" && m_present.settings_open) continue;
                (void)m_present.ui_router.SetScreenActive(screen, false);
            }
            for (const auto& screen : commands.show_screens) {
                (void)m_present.ui_router.SetScreenActive(screen, true);
            }
        }
        m_present.ui_router.SyncToHost(*host);
        if (m_present.preview.Active() && !host->HasActiveDocument()) {
            ApplyPreviewAction({.action_id = "preview-discard"});
        }
    }
    commands.ClearUpdates();
}

void Client::ApplyPreviewAction(const OverlayAction& action) {
    auto& preview = m_present.preview;
    auto& compare = m_present.compare;
    const auto& id = action.action_id;
    if (id == "preview-scale" && !preview.Active()) {
        preview.Begin(m_present.settings, m_present.spaces.platform_res);
        compare = {};
    }
    if (!preview.Active()) return;
    if (id == "preview-scale") {
        i32 scale = 0;
        const auto* const end = action.value.data() + action.value.size();
        const auto parsed = std::from_chars(action.value.data(), end, scale);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return;
        preview.Draft().ui.ui_scale_percent =
            std::clamp(scale, settings::kMinUiScalePercent, settings::kMaxUiScalePercent);
    } else if (id == "preview-compare") {
        compare.SetMode(ui::StudioCompareMode::Blink);
        compare.ToggleBlink();
        preview.SetCompareHeld(compare.BlinkShowingB());
    } else if (id == "preview-apply") {
        (void)preview.ConfirmApply(m_present.settings);
    } else if (id == "preview-discard" || id == "cancel") {
        auto window = m_present.spaces.platform_res;
        preview.DiscardChanges(m_present.settings, window);
    }
    if (!preview.Active()) compare.SetMode(ui::StudioCompareMode::Off);
    m_present.renderer.SetCompareSplit(compare.Mode() == ui::StudioCompareMode::Wipe ? compare.WipeRatio() : 0.0f);
    m_present.overlay_host->SyncBinding("preview.pending", preview.HasUnappliedChanges() ? "1" : "0");
    m_present.overlay_host->SyncBinding("preview.original", preview.CompareHeld() ? "1" : "0");
    SyncViewportForFrame();
}

std::vector<OverlayAction> Client::DrainOverlayActions() {
    return std::exchange(m_present.pending_actions, {});
}

void Client::UpdateHaptics(f32 dt) {
    if (sim::IsResimulating()) {
        m_sim.bridge.frame.rumble = {};
        return;
    }
    constexpr f32 kMsPerSecond = 1000.0f;
    constexpr f32 kMotorRange = std::numeric_limits<u16>::max();
    const auto& options = m_sim.options;
    const auto& feedback = m_present.settings.gameplay;
    const FeedbackGatePolicy gate{.vanilla = options.vanilla || m_sim.bridge.perf.vanilla_mode,
                                  .focused = !options.offscreen && m_present.window.HasFocus(),
                                  .combat_vib = feedback.vibration_combat,
                                  .ui_vib = feedback.vibration_ui};
    const auto pulse = std::exchange(m_sim.bridge.frame.rumble, {});
    auto output = FilterRumbleOutput(gate, FeedbackCategory::Combat, pulse.low_frequency, pulse.high_frequency,
                                     pulse.duration_ms);
    const auto motors = m_present.haptics.Step(dt * kMsPerSecond);
    if (!output.active && motors.active) {
        auto ui_gate = gate;
        ui_gate.vibration_strength = static_cast<f32>(feedback.vibration_strength) / settings::kMaxVibrationStrength;
        output = FilterRumbleOutput(ui_gate, FeedbackCategory::Ui, motors.low_u16 / kMotorRange,
                                    motors.high_u16 / kMotorRange, static_cast<u32>(std::ceil(kHapticQuantumMs)));
    }
    if (output.active) m_present.window.Rumble(output.low_frequency, output.high_frequency, output.duration_ms);
}

void Client::ProcessPlaybackStream(bool fast) {
    auto* stream = m_sim.playback_stream ? &*m_sim.playback_stream : nullptr;
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (IsPcmCaptureOpen()) {
        WritePcmCapture(stream->stereo);
        m_sim.bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
    if (!fast) {
        const auto mode = m_sim.options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        m_present.media.Submit(stream->stereo, m_sim.bridge.frame, mode, stream->sample_rate);
    }
    stream->stereo = {};
}

void Client::TickGame(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    bridge.input = !options.standalone && m_present.media.PlayingMovie() ? InputSnapshot{} : input;
    if (!options.offscreen) {
        bridge.input.input_glyph_family = static_cast<u8>(m_present.window.ActiveInputGlyphFamily());
    }
    RecordClientReplayInput(*this, bridge.input);
    ForwardOverlayInput(bridge.input);
    PrepareClientReplayInput(*this, bridge.input, bridge);
    for (const OverlayAction& action : DrainOverlayActions()) {
        i64 parsed_value = 0;
        if (!action.value.empty()) {
            const char* end = action.value.data() + action.value.size();
            const auto res = std::from_chars(action.value.data(), end, parsed_value);
            if (res.ec != std::errc{} || res.ptr != end) parsed_value = 0;
        }
        bridge.frame.ui_action_queue.push_back(UiActionEvent{
            .action_type = static_cast<u32>(action.kind),
            .screen_id = m_present.screen_registry.MaskForScreen(action.screen_id),
            .element_hash = core::Fnv1a64Str(action.action_id),
            .value_i64 = parsed_value,
        });
    }
    m_sim.runtime.BeginFrame(dt);
    m_sim.host.Tick(dt);
    const bool resimulating = sim::IsResimulating();
    if (resimulating) {
        bridge.frame.vfx_cues.clear();
        bridge.frame.audio_triggers.clear();
        bridge.frame.audio_commands.clear();
        bridge.frame.ui_commands.notifications.clear();
        bridge.frame.rumble = {};
    } else if (!options.vanilla) {
        m_present.renderer.StepVisualFx(static_cast<f32>(dt));
    }
    const bool update_media = !options.standalone || !options.packs.empty() || m_sim.playback_stream.has_value();
    const bool had_stream_pcm = m_sim.playback_stream.has_value() && !m_sim.playback_stream->stereo.empty();
    ProcessPlaybackStream(fast);
    SyncOverlayCommands(static_cast<f32>(dt));
    bridge.frame.ui_replaced_screens_mask = ActiveReplacedUiScreensMask();
    if (!m_present.media.PlayingMovie()) {
        if (extract) {
            ExtractGameFrame();
        } else if ((options.capture_only || HasActiveClientReplay(*this) || HasPendingClientSubstepInput(*this)) &&
                   !SyncClientBridgeHudFromHost(m_sim.host, bridge)) {
            ExtractGameFrame();
        }
    }
    bool wrote_direct_pcm = had_stream_pcm;
    if (!bridge.frame.pcm_buffer.empty() && bridge.frame.pcm_sample_rate != 0u) {
        WritePcmCapture(bridge.frame.pcm_buffer);
        if (IsPcmCaptureOpen()) {
            bridge.frame.counters.emplace_back("sample_rate", bridge.frame.pcm_sample_rate);
        }
        wrote_direct_pcm = true;
        SubmitFramePcm(bridge.frame, m_present.media, options.offscreen, fast);
    }
    if (IsPcmCaptureOpen() && update_media && bridge.frame.pcm_sample_rate == 0u) {
        const u32 capture_rate = m_sim.playback_stream && m_sim.playback_stream->sample_rate > 0u
                                     ? m_sim.playback_stream->sample_rate
                                     : kCaptureDefaultSampleRate;
        PcmCaptureSynth& synth = AcquirePcmSynth(*this, m_adapter, options, capture_rate);
        synth.MirrorFrame(bridge.frame, options.mute_audio);
        if (!wrote_direct_pcm) {
            WritePcmCapture(synth.RenderTickPcm(dt));
        }
    }
    m_present.media.ApplyFrameAudio(bridge.frame);
    if (update_media) {
        const auto& audio = m_present.settings.audio;
        m_present.media.Update(bridge.frame, dt, bridge.width, bridge.height, audio.muted ? 0.0f : audio.volume);
    } else {
        bridge.frame.audio_triggers.clear();
    }
    UpdateHaptics(static_cast<f32>(dt));
    m_sim.runtime.EndFrame();
    FinishClientReplayTick(*this, m_sim.host, bridge, m_core.rng);
}

} // namespace client
