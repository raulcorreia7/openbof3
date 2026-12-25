#include "client.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

namespace client {

using namespace core;
using namespace sim;

namespace {

void FlushFramePcm(sim::RenderFrameOutput& frame, std::ofstream& pcm, Media& media, bool offscreen, bool fast) {
    if (frame.pcm_buffer.empty() || frame.pcm_sample_rate == 0u) return;
    if (pcm.is_open()) {
        const Span<const i16> samples{frame.pcm_buffer};
        pcm.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size_bytes()));
        if (!pcm) throw std::runtime_error("PCM capture write failed");
    }
    if (!fast) {
        const auto mode = offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        media.Submit(frame.pcm_buffer, frame, mode);
    }
    frame.pcm_buffer.clear();
}

void BindUiModelUpdate(IUIBackend& ui_backend, const UIBindingUpdate& upd) {
    switch (upd.kind) {
    case UIBindingUpdate::Kind::Bool:
        ui_backend.BindModel(upd.key, upd.flag);
        break;
    case UIBindingUpdate::Kind::Int:
        ui_backend.BindModel(upd.key, upd.integer);
        break;
    case UIBindingUpdate::Kind::Float:
        ui_backend.BindModel(upd.key, upd.number);
        break;
    case UIBindingUpdate::Kind::Text:
        ui_backend.BindModel(upd.key, upd.text);
        break;
    }
}

[[nodiscard]] Str ScreenShortName(StrView screen_id) {
    const usize dot = screen_id.rfind('.');
    return Str{dot == StrView::npos ? screen_id : screen_id.substr(dot + 1u)};
}

Opt<std::vector<byte>> ReadVfsBytes(const io::AsyncVFS& vfs, StrView path) {
    const auto snap = vfs.Snapshot();
    const auto st = snap.Stat(path);
    if (!st || st->directory) return std::nullopt;
    std::vector<byte> buf(static_cast<usize>(st->size));
    if (st->size > 0u) {
        const auto read = snap.ReadRange(path, 0u, std::span<std::byte>{buf});
        if (!read || *read != buf.size()) return std::nullopt;
    }
    return buf;
}

void MountScreenFromVfs(IUIBackend& ui_backend, const io::AsyncVFS& vfs, const Str& screen_id,
                        std::vector<Str>& mounted) {
    const Str short_name = ScreenShortName(screen_id);
    const Str ext = ui_backend.BackendName() == "rmlui" ? ".rml" : ".toml";
    const Str path = "ui/screens/" + short_name + ext;
    const auto data = ReadVfsBytes(vfs, path);
    if (!data) return;
    const StrView markup{reinterpret_cast<const char*>(data->data()), data->size()};
    if (!ui_backend.MountDocument(core::StrID{screen_id}, markup)) return;
    if (std::ranges::find(mounted, screen_id) == mounted.end()) mounted.push_back(screen_id);
}

void UnmountScreenDoc(IUIBackend& ui_backend, const Str& screen_id, std::vector<Str>& mounted) {
    (void)ui_backend.UnmountDocument(core::StrID{screen_id});
    std::erase(mounted, screen_id);
}

void ApplyFrameUiCommands(sim::RenderFrameOutput& frame, IUIBackend* ui_backend, const io::AsyncVFS& vfs,
                          std::vector<Str>& mounted_screens, NotificationCenter& notifications) {
    constexpr u8 kMaxNotificationSeverity = static_cast<u8>(NotificationSeverity::Fallback);
    constexpr u8 kGameNotifyPriority = 1u;
    using core::operator""_id;
    if (ui_backend) {
        for (const auto& screen : frame.ui_commands.show_screens) {
            ui_backend->BindModel("screen." + screen + ".visible", true);
            MountScreenFromVfs(*ui_backend, vfs, screen, mounted_screens);
        }
        for (const auto& screen : frame.ui_commands.hide_screens) {
            ui_backend->BindModel("screen." + screen + ".visible", false);
            UnmountScreenDoc(*ui_backend, screen, mounted_screens);
        }
        for (const auto& upd : frame.ui_commands.bindings) {
            BindUiModelUpdate(*ui_backend, upd);
        }
    }
    for (const auto& note : frame.ui_commands.notifications) {
        const auto sev = static_cast<NotificationSeverity>(std::min<u8>(note.severity, kMaxNotificationSeverity));
        const NotificationRequest req{sev,          "game.notify"_id,    note.title, note.body,
                                      note.ttl_sec, kGameNotifyPriority, true};
        (void)notifications.Push(req);
        if (ui_backend && !mounted_screens.empty()) (void)ui_backend->PushNotification(req);
    }
    frame.ui_commands = {};
}

} // namespace

void Client::ReloadHotSwapMods(bool& all_ok, Str& error_detail) {
    if (!m_sim.host.IsLoaded() || !contract::ModuleSupportsReloadMods(m_sim.host.ModuleApi())) return;
    std::vector<StrView> mod_views;
    mod_views.reserve(m_sim.options.mods.size());
    for (const Str& m : m_sim.options.mods) mod_views.emplace_back(m);
    if (!m_sim.host.ReloadMods(mod_views)) {
        all_ok = false;
        error_detail = "mod reload rejected (rolled back)";
    }
}

void Client::ReloadHotSwapShaders(bool& all_ok, Str& error_detail) {
    if (!all_ok || m_sim.options.shader_dir.empty()) return;
    if (!m_present.renderer.ReloadShaders(m_sim.options.shader_dir.c_str())) {
        all_ok = false;
        const StrView err = m_present.renderer.LastShaderError();
        error_detail = err.empty() ? Str{"shader reload failed (rolled back)"} : Str{err};
    }
}

void Client::ReloadHotSwapUiDocs(bool& all_ok, Str& error_detail) {
    if (!m_services.ui_backend || m_services.mounted_screens.empty()) return;
    const auto screens_copy = m_services.mounted_screens;
    const StrView ext = m_services.ui_backend->BackendName() == "rmlui" ? ".rml" : ".toml";
    for (const Str& screen_id : screens_copy) {
        Str path = "ui/screens/";
        path += ScreenShortName(screen_id);
        path += ext;
        const auto data = ReadVfsBytes(m_core.vfs, path);
        if (!data) continue;
        const StrView markup{reinterpret_cast<const char*>(data->data()), data->size()};
        if (!m_services.ui_backend->MountDocument(core::StrID{screen_id}, markup)) {
            all_ok = false;
            if (error_detail.empty()) error_detail = "UI document syntax error in " + path + " (rolled back)";
        }
    }
}

void Client::PerformAtomicHotSwap() {
    constexpr f32 kReloadNoticeTtlSec = 3.5f;
    constexpr u8 kReloadNoticePriority = 2u;
    using core::operator""_id;

    bool all_ok = true;
    Str error_detail;
    ReloadHotSwapMods(all_ok, error_detail);
    ReloadHotSwapShaders(all_ok, error_detail);
    (void)m_core.assets.InvalidateAll();
    ReloadHotSwapUiDocs(all_ok, error_detail);

    m_overlays.mod_overlay.Invalidate();
    if (m_sim.options.dev_mode) m_overlays.dev_overlay.NoteModReload();

    (void)m_services.notifications.Push(
        {all_ok ? NotificationSeverity::Success : NotificationSeverity::Error, "hotswap.f6"_id, "Hot-Swap (F6)",
         all_ok ? StrView{"Packs, shaders, UI, and assets reloaded"} : StrView{error_detail}, kReloadNoticeTtlSec,
         kReloadNoticePriority, true});
}

void Client::ProcessPlaybackStream(bool fast) {
    auto* stream = m_sim.world.Registry().ctx().find<PlaybackStream>();
    if (!stream) return;
    if (stream->stereo.size() % 2 != 0) throw std::runtime_error("incomplete stereo frame");
    if (m_session.pcm && m_session.pcm->is_open()) {
        const auto samples = stream->stereo;
        if (!samples.empty())
            m_session.pcm->write(reinterpret_cast<const char*>(samples.data()),
                                 static_cast<std::streamsize>(samples.size_bytes()));
        if (!(*m_session.pcm)) throw std::runtime_error("PCM capture write failed");
        m_sim.bridge.frame.counters.emplace_back("sample_rate", stream->sample_rate);
    }
    // Record every source sample above. Do not queue accelerated PCM at normal device speed.
    if (!fast) {
        const auto mode = m_sim.options.offscreen ? Media::Playback::Offscreen : Media::Playback::Live;
        m_present.media.Submit(stream->stereo, m_sim.bridge.frame, mode);
    }
    stream->stereo = {};
}

void Client::TickGame(const InputSnapshot& input, f64 dt, bool fast, bool extract) {
    auto& bridge = m_sim.bridge;
    const auto& options = m_sim.options;
    bridge.input = !options.standalone && m_present.media.PlayingMovie() ? InputSnapshot{} : input;
    m_sim.world.BeginFrame(dt);
    m_sim.host.Tick(dt);
    const bool update_media =
        !options.standalone || !options.packs.empty() || m_sim.world.Registry().ctx().find<PlaybackStream>() != nullptr;
    ProcessPlaybackStream(fast);
    // End the audio borrow before another game callback. Movies own the display while playing.
    if (extract && !m_present.media.PlayingMovie()) m_sim.host.RenderExtract(bridge.present_alpha);
    if (m_session.pcm) FlushFramePcm(bridge.frame, *m_session.pcm, m_present.media, options.offscreen, fast);
    m_present.media.ApplyFrameAudio(bridge.frame);
    if (update_media) m_present.media.Update(bridge.frame, dt, bridge.width, bridge.height);
    if (bridge.frame.rumble.duration_ms > 0u) {
        m_present.window.Rumble(bridge.frame.rumble.low_frequency, bridge.frame.rumble.high_frequency,
                                bridge.frame.rumble.duration_ms);
        bridge.frame.rumble = {};
    }
    ApplyFrameUiCommands(bridge.frame, m_services.ui_backend.get(), m_core.vfs, m_services.mounted_screens,
                         m_services.notifications);
    const f32 dt_f = static_cast<f32>(dt);
    NextGenFrameInputs ng_inputs{};
    ng_inputs.dt_sec = dt_f;
    ng_inputs.focus_world_pos = bridge.frame.position;
    ng_inputs.update_feedback = true;
    m_services.nextgen.StepFrame(ng_inputs);
    (void)m_services.notifications.Update(dt_f);
    if (m_services.ui_backend) m_services.ui_backend->Update(dt_f);
    m_sim.world.EndFrame();
}

void Client::ReclaimOverlays() noexcept {
    if (m_services.lent_ui_quads > 0u && m_sim.bridge.frame.quads.size() >= m_services.lent_ui_quads) {
        m_sim.bridge.frame.quads.resize(m_sim.bridge.frame.quads.size() - m_services.lent_ui_quads);
    }
    if (m_services.lent_ui_labels > 0u && m_sim.bridge.frame.labels.size() >= m_services.lent_ui_labels) {
        m_sim.bridge.frame.labels.resize(m_sim.bridge.frame.labels.size() - m_services.lent_ui_labels);
    }
    m_services.lent_ui_quads = 0u;
    m_services.lent_ui_labels = 0u;
    m_overlays.dev_overlay.Reclaim(m_sim.bridge.frame);
    m_overlays.editor_workspace.Reclaim(m_sim.bridge.frame);
    m_overlays.mod_overlay.Reclaim(m_sim.bridge.frame);
}

void Client::DrawOverlays() {
    auto& bridge = m_sim.bridge;
    if (m_services.ui_backend && !m_services.mounted_screens.empty() && bridge.width > 0u && bridge.height > 0u) {
        constexpr u32 kUiOverlayBaseLayer = 180u;
        m_services.ui_arena.Reset();
        ArenaUIDrawList list(m_services.ui_arena);
        const f32 inv_w = 1.0f / static_cast<f32>(bridge.width);
        const f32 inv_h = 1.0f / static_cast<f32>(bridge.height);
        (void)m_services.ui_backend->Render(
            UIRenderTarget{static_cast<f32>(bridge.width), static_cast<f32>(bridge.height), 1.0f, &list});
        for (const UIDrawQuad& q : list.Quads()) {
            if (q.rgba.w <= 0.0f) continue;
            bridge.frame.quads.push_back(sim::RenderQuad2D{q.rect.x * inv_w, q.rect.y * inv_h, q.rect.w * inv_w,
                                                           q.rect.h * inv_h, q.rgba, 0.0f,
                                                           kUiOverlayBaseLayer + q.layer});
            ++m_services.lent_ui_quads;
        }
        for (const UIDrawLabel& lbl : list.Labels()) {
            if (lbl.text.empty()) continue;
            bridge.frame.labels.push_back(sim::RenderLabel{lbl.rect.x * inv_w, lbl.rect.y * inv_h,
                                                           lbl.rect.h * inv_h * lbl.font_scale, Str{lbl.text}, lbl.rgba,
                                                           kUiOverlayBaseLayer + lbl.layer});
            ++m_services.lent_ui_labels;
        }
    }
    if (m_overlays.mod_overlay.IsOpen()) {
        auto* mod_options = m_sim.world.Registry().ctx().find<ModOptions>();
        if (!mod_options) {
            m_overlays.mod_overlay.Sync(nullptr);
        } else {
            m_overlays.mod_overlay.Draw(bridge.frame, *mod_options, bridge.width, bridge.height);
        }
    }
    if (m_overlays.editor_workspace.IsOpen()) {
        m_overlays.editor_workspace.Draw(bridge.frame, BuildEditorSnapshot(), bridge.width, bridge.height);
    }
    if (m_sim.options.dev_mode) {
        m_overlays.dev_overlay.Draw(bridge.frame, bridge.width, bridge.height);
    }
}

} // namespace client
