#pragma once

#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <bof3/render/audio/str_stream_player.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <array>
#include <limits>
#include <memory>
#include <sdk/host_bridge.hpp>
#include <vector>

namespace bof3::ui::title {

using ::core::byte;
using ::core::f32;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr StrView kCapcomLogoStrPath = "LOGO/CAPCOM30.STR";

enum class FmvStatus : u8 {
    Idle = 0,
    Playing,
    Completed,
    Skipped,
    Unavailable,
};

// Streams a PS1 STR MDEC+XA movie directly from an io::Vfs ByteSource (works identically for .cue ISO
// mounts and extracted disc folders) without buffering the full movie in memory or emitting fake text quads.
class FmvStage {
public:
    FmvStage() = default;

    // Opens `vfs_path` (trying exact and lowercase variants) from `vfs` and prepares StrStreamPlayer.
    [[nodiscard]] bool OpenFromVfs(const io::Vfs& vfs, StrView vfs_path, audio::SPUSynth* audio_sink = nullptr);

    // Opens directly from an already-opened ByteSource (takes ownership).
    [[nodiscard]] bool OpenSource(std::unique_ptr<io::ByteSource> source, audio::SPUSynth* audio_sink = nullptr);

    void Close() noexcept;

    // Advances playback by one gameplay tick. Decodes the next STR MDEC frame on cadence or skips on input.
    [[nodiscard]] FmvStatus Tick(u32 pressed) noexcept;

    // Renders the current decoded MDEC RGBA video frame into `frame` (letterboxed 4:3 inside viewport).
    void Render(sim::RenderFrameOutput& frame, f32 aspect_ratio, u32 layer = 2u) const;

    [[nodiscard]] FmvStatus Status() const noexcept { return m_status; }
    [[nodiscard]] bool IsPlaying() const noexcept { return m_status == FmvStatus::Playing; }
    [[nodiscard]] u32 DecodedFrames() const noexcept { return m_player.DecodedFrameCount(); }
    [[nodiscard]] u32 PresentedFrameCount() const noexcept { return m_frames_presented; }
    [[nodiscard]] u32 DemuxedAudioSectors() const noexcept { return m_player.DemuxedAudioSectors(); }
    [[nodiscard]] const audio::StrVideoFrame& CurrentFrame() const noexcept { return m_player.CurrentFrame(); }

    // Number of VSync ticks per decoded STR video frame (default 2 = 2 VSyncs per 30 fps frame at 60 Hz).
    void SetTicksPerVideoFrame(u32 ticks_per_frame) noexcept {
        m_ticks_per_frame = ticks_per_frame > 0u ? ticks_per_frame : 1u;
    }

private:
    std::unique_ptr<io::ByteSource> m_source;
    audio::StrStreamPlayer m_player{};
    // Two-slot scratch keeps view pointers valid across Render, changes address per decoded frame,
    // and avoids reallocating the full RGBA frame buffer every tick.
    mutable std::array<std::vector<byte>, 2> m_frame_scratch{};
    mutable u32 m_cached_frame_count = std::numeric_limits<u32>::max();
    mutable u32 m_cached_width = 0u;
    mutable u32 m_cached_height = 0u;
    mutable usize m_cached_size = 0u;
    mutable u8 m_scratch_slot = 0u;
    mutable u32 m_frames_presented = 0u;
    FmvStatus m_status = FmvStatus::Idle;
    u32 m_tick_accum = 0u;
    u32 m_ticks_per_frame = 2u;
    bool m_has_frame = false;
};

} // namespace bof3::ui::title
