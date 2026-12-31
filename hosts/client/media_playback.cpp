#include "media/internal.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace client {

namespace {

void Present(sim::RenderFrameOutput& frame, const sim::RenderImage& image, u32 width, u32 height) {
    frame.quads.clear();
    frame.triangles.clear();
    frame.labels.clear();
    frame.images.clear();
    frame.clear_color = {0, 0, 0, 1};
    if (!image.width || !image.height || !width || !height) return;
    auto& out = frame.images.emplace_back(image);
    const auto scale = std::min(static_cast<f32>(width) / static_cast<f32>(out.width),
                                static_cast<f32>(height) / static_cast<f32>(out.height));
    out.w = scale * static_cast<f32>(out.width) / static_cast<f32>(width);
    out.h = scale * static_cast<f32>(out.height) / static_cast<f32>(height);
    out.x = (1.0f - out.w) * 0.5f;
    out.y = (1.0f - out.h) * 0.5f;
}

void PushOffscreenBlocking(core::audio::AdaptiveRingResampler& resampler, const i16* data, u32 total_frames) {
    using namespace std::chrono_literals;
    u32 pushed = 0u;
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (pushed < total_frames) {
        const u32 accepted = resampler.PushS16(data + static_cast<usize>(pushed) * 2u, total_frames - pushed);
        pushed += accepted;
        if (pushed < total_frames) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("audio device stopped draining offscreen playback");
            }
            std::this_thread::sleep_for(4ms);
        }
    }
}

[[nodiscard]] u32 ResolveSubmitSampleRate(u32 explicit_rate, u32 frame_rate, u32 device_rate) noexcept {
    if (explicit_rate > 0u) return explicit_rate;
    return frame_rate > 0u ? frame_rate : device_rate;
}

} // namespace

Media::Media() : m_impl(core::MakeHeapBox<Impl>()) {}
Media::~Media() = default;

void Media::SyncFrameAudioAssets(sim::RenderFrameOutput& frame) {
    if (m_audio) {
        for (const auto& bank : frame.audio_banks) {
            if (bank.bank_id == 0u || bank.bytes.empty()) continue;
            if (auto decoded = DecodeAudioMemory(bank.bytes, m_audio->SampleRate(), m_audio->Channels())) {
                m_bank_clips.insert_or_assign(bank.bank_id, std::move(*decoded));
            }
        }
        for (const auto& synth : frame.audio_synths) {
            if (synth.fn == nullptr || synth.name.empty()) continue;
            m_attached_synth_name = synth.name;
            const AudioSynthNode node{ENGINE_AUDIO_SYNTH_ABI_VERSION, sizeof(AudioSynthNode),
                                      m_attached_synth_name.c_str(), synth.user_data, synth.fn};
            (void)m_audio->AttachSynthNode(node);
        }
    }
    frame.audio_banks.clear();
    frame.audio_synths.clear();
}

void Media::PlayVoiceCommand(const sim::AudioCommand& cmd, const Vec3& listener_pos) {
    if (!m_audio) return;
    const AudioClip* clip = nullptr;
    if (const auto it = m_bank_clips.find(cmd.id); it != m_bank_clips.end()) {
        clip = &it->second;
    } else if (cmd.id < m_clips.size()) {
        clip = &m_clips[static_cast<usize>(cmd.id)];
    }
    if (clip == nullptr) return;
    const Vec3 pos = cmd.spatial ? cmd.position : listener_pos;
    const VoiceHandle vh = m_audio->PlayVoice(clip, pos, cmd.gain, cmd.loop);
    if (vh.Valid()) m_voice_handles.insert_or_assign(cmd.id, vh);
}

void Media::ApplyVoiceParams(const sim::AudioCommand& cmd) {
    if (!m_audio) return;
    VoiceHandle vh{static_cast<u32>(cmd.id)};
    if (const auto it = m_voice_handles.find(cmd.id); it != m_voice_handles.end()) {
        vh = it->second;
    }
    if (!vh.Valid()) return;
    (void)m_audio->SetVoiceAutoVol(vh, cmd.gain, 0.0f);
    (void)m_audio->SetVoicePitchRatio(vh, cmd.pitch);
    (void)m_audio->SetVoicePan(vh, cmd.pan);
}

void Media::ApplyAudioCommand(const sim::AudioCommand& cmd, sim::RenderFrameOutput& frame) {
    switch (cmd.kind) {
    case sim::AudioCommand::Kind::PlayMusic:
        frame.background_music = static_cast<u32>(cmd.id);
        frame.stop_media = false;
        break;
    case sim::AudioCommand::Kind::StopMusic:
        frame.background_music = 0u;
        frame.stop_media = true;
        break;
    case sim::AudioCommand::Kind::PlaySound:
        frame.audio_triggers.push_back({static_cast<u32>(cmd.id), cmd.gain, cmd.position, cmd.spatial});
        break;
    case sim::AudioCommand::Kind::PlayVoice:
        PlayVoiceCommand(cmd, frame.audio_mix.listener_pos);
        break;
    case sim::AudioCommand::Kind::SetReverb:
        // Avoid double reverb on top of continuous game-mixed PCM (e.g., SPU StudioFloat32 reverb).
        if (m_audio && !m_impl->playlist.continuous.load(std::memory_order_acquire)) {
            m_audio->SetReverbEnabled(cmd.mode != 0u);
        }
        break;
    case sim::AudioCommand::Kind::SetVoiceParams:
        ApplyVoiceParams(cmd);
        break;
    }
}

void Media::ApplyFrameAudio(sim::RenderFrameOutput& frame) {
    SyncFrameAudioAssets(frame);
    if (frame.audio_commands.empty()) return;
    for (const auto& cmd : frame.audio_commands) {
        ApplyAudioCommand(cmd, frame);
    }
    frame.audio_commands.clear();
}

bool Media::Open(const platform::os::DynLib& adapter, cstr source, cstr movie_path, std::vector<Str>* catalog,
                 bool mute_audio, u32 stream_rate, const io::AsyncVFS* vfs, bool capture_pcm,
                 bool expect_continuous_pcm) {
    if (m_audio && m_audio->IsOutputStreamOpen()) return false;
    const bool skip_audio_synth = mute_audio && !capture_pcm;
    const bool expect_continuous = (stream_rate != 0u) || expect_continuous_pcm;
    m_impl->playlist.skip_audio_decode = skip_audio_synth;
    m_impl->playlist.continuous.store(expect_continuous, std::memory_order_release);
    const u32 target_rate = stream_rate ? stream_rate : 48000u;
    m_audio = core::MakeHeapBox<SoundWorld>(target_rate);
    m_impl->playlist.pcm_resampler.Configure(target_rate, target_rate);
    if (!m_impl->playlist.LoadAudioAssets(adapter, source, m_clips, catalog, !skip_audio_synth)) return false;
    if (!skip_audio_synth && m_clips.empty() && vfs != nullptr && !adapter.IsLoaded()) {
        LoadVfsAudioClips(*vfs, target_rate, m_clips);
    }
    if (!expect_continuous && !m_clips.empty() && !m_clips.front().pcm_interleaved.empty()) {
        m_impl->playlist.startup = &m_clips.front();
        m_impl->playlist.score.Request(std::nullopt);
        m_impl->playlist.score.Update(m_impl->playlist);
    }
    if (!m_impl->playlist.OpenConfiguredMovie(adapter, movie_path, m_movie, *m_audio, m_opening_skip_mask))
        return false;
    if (!m_movie && !m_impl->playlist.Attach(*m_audio)) return false;
    m_movie_state = PlayingMovie() ? MoviePlaybackState::Opening : MoviePlaybackState::Idle;
    if (!mute_audio && !m_audio->OpenOutputStream()) {
        std::cerr << "Warning: audio output unavailable on this host; continuing in silent mode.\n";
    }
    return true;
}

u32 Media::RequestedScore() const noexcept {
    return m_impl->playlist.score.requested.value_or(0u);
}

u32 Media::ActiveSelection() const {
    return m_impl->playlist.active.load(std::memory_order_relaxed);
}

bool Media::PlayingMovie() const {
    return m_impl->playlist.video || (m_movie && m_movie->decoder);
}

bool Media::ShouldSkip(const sim::InputSnapshot& input) const {
    if (!PlayingMovie()) return false;
    if (m_opening_skip_mask) return ((input.held_mask | input.pressed_mask) & m_opening_skip_mask) != 0;
    return (input.pressed_mask & (sim::HostInputConfirm | sim::HostInputCancel)) != 0;
}

void Media::SkipMovie() {
    m_movie_state = MoviePlaybackState::Stopping;
    m_opening_skip_mask = 0;
    if (m_impl->playlist.video) {
        m_impl->playlist.preview.Current().images.clear();
        m_impl->playlist.video = false;
        m_impl->playlist.preview.Request(0);
    } else if (m_movie && m_movie->decoder) {
        m_movie->decoder.reset();
        (void)m_impl->playlist.Attach(*m_audio);
    }
    m_movie_state = MoviePlaybackState::Idle;
}

void Media::Submit(Span<const i16> stereo, sim::RenderFrameOutput& frame, Playback mode, u32 source_sample_rate) {
    if (stereo.empty() || !m_audio || !m_audio->IsOutputStreamOpen() || (m_movie && m_movie->decoder)) return;
    auto& sink = m_impl->playlist;
    const u32 src_rate = ResolveSubmitSampleRate(source_sample_rate, frame.pcm_sample_rate, m_audio->SampleRate());
    sink.pcm_resampler.SetSourceSampleRate(src_rate);
    sink.pcm_resampler.SetOutputSampleRate(m_audio->SampleRate());
    sink.continuous.store(true, std::memory_order_release);
    // Avoid double DC-blocking, limiting, or reverb in SoundWorld on top of continuous game-mixed PCM.
    m_audio->SetStudioMastering(false);
    m_audio->SetReverbEnabled(false);

    const u32 total_frames = static_cast<u32>(stereo.size() / 2u);
    sink.submitted += total_frames;
    if (mode == Playback::Live) {
        (void)sink.pcm_resampler.PushS16(stereo.data(), total_frames);
    } else {
        PushOffscreenBlocking(sink.pcm_resampler, stereo.data(), total_frames);
    }
    frame.counters.emplace_back("pcm", sink.submitted);
    frame.counters.emplace_back("dropped_pcm", sink.pcm_resampler.DroppedFrames());
    frame.counters.emplace_back("pcm_underruns", sink.pcm_resampler.UnderrunCount());
}

bool Media::PresentOpening(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    if (m_movie_state != MoviePlaybackState::Opening) return false;
    if (PresentVideo(frame, dt, width, height)) return true;
    frame.images.clear();
    frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    return false;
}

bool Media::PresentVideo(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    const auto elapsed = std::clamp(dt, 0.0, 0.25);
    if (m_movie && m_movie->decoder) {
        const bool active = m_movie->Step(elapsed);
        m_movie_frames = m_movie->frames;
        if (active) {
            if (m_movie_state == MoviePlaybackState::Idle) m_movie_state = MoviePlaybackState::InGameStream;
            Present(frame, m_movie->image, width, height);
            return true;
        }
        SkipMovie();
        frame.images.clear();
        frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    if (m_impl->playlist.video) {
        const auto& track = m_impl->playlist.preview.Current();
        const auto index = static_cast<usize>(m_impl->playlist.video_position);
        m_impl->playlist.video_position += elapsed * track.fps;
        if (index < track.images.size()) {
            if (m_movie_state == MoviePlaybackState::Idle) m_movie_state = MoviePlaybackState::InGameStream;
            m_movie_frames = index + 1;
            Present(frame, track.images[index], width, height);
            return true;
        }
        SkipMovie();
        frame.images.clear();
        frame.clear_color = core::Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    return false;
}

void Media::Update(sim::RenderFrameOutput& frame, f64 dt, u32 width, u32 height) {
    m_last_trigger_count = 0u;
    m_audio->SetBusMix(frame.audio_mix.master, frame.audio_mix.sfx, frame.audio_mix.mono);
    m_impl->playlist.music_gain.store(std::clamp(frame.audio_mix.music, 0.0f, 2.0f), std::memory_order_relaxed);
    (void)m_audio->SetListener(frame.audio_mix.listener_pos, frame.audio_mix.listener_right);
    m_impl->playlist.Update(frame);
    if (PresentVideo(frame, dt, width, height)) {
        frame.audio_triggers.clear();
        return;
    }
    m_last_trigger_count = frame.audio_triggers.size();
    for (const auto& trigger : frame.audio_triggers) {
        const usize index = static_cast<usize>(trigger.sound_id) + 1;
        const Vec3 pos = trigger.spatial ? trigger.world_pos : frame.audio_mix.listener_pos;
        if (index < m_clips.size()) (void)m_audio->PlayClip(&m_clips[index], pos, trigger.gain);
    }
    frame.audio_triggers.clear();
}

void Media::SetAudioMastering(bool studio_mastering, bool audio_ducking) noexcept {
    if (!m_audio) return;
    m_audio->SetStudioMastering(studio_mastering);
    m_audio->SetAudioDucking(audio_ducking);
}

bool Media::IsAudioActive() const noexcept {
    return m_audio && m_audio->IsOutputStreamOpen() && !m_audio->IsMuted() && !m_audio->IsPaused();
}

void Media::Shutdown() noexcept {
    if (m_audio) {
        (void)m_audio->DetachSynthNode();
        m_audio.reset();
    }
    m_attached_synth_name.clear();
}

void PushOffscreenBlocking(core::audio::AdaptiveRingResampler& resampler, const i16* data, u32 total_frames) {
    using namespace std::chrono_literals;
    u32 pushed = 0u;
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (pushed < total_frames) {
        const u32 accepted = resampler.PushS16(data + static_cast<usize>(pushed) * 2u, total_frames - pushed);
        pushed += accepted;
        if (pushed < total_frames) {
            if (std::chrono::steady_clock::now() >= deadline) {
                throw std::runtime_error("audio device stopped draining offscreen playback");
            }
            std::this_thread::sleep_for(4ms);
        }
    }
}

[[nodiscard]] u32 ResolveSubmitSampleRate(u32 explicit_rate, u32 frame_rate, u32 device_rate) noexcept {
    if (explicit_rate > 0u) return explicit_rate;
    return frame_rate > 0u ? frame_rate : device_rate;
}

} // namespace client
