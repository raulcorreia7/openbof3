#include <bof3/render/ui/fmv_stage.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace bof3::ui::title {
namespace {

constexpr u32 kSkipInputMask = sim::HostInputConfirm | sim::HostInputMenu;
constexpr usize kRgbaBytes = 4u;

[[nodiscard]] core::Str ToLowerAscii(StrView s) {
    core::Str out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<u8>(ch)));
    }
    return out;
}

[[nodiscard]] core::Str ToUpperAscii(StrView s) {
    core::Str out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
    }
    return out;
}

} // namespace

bool FmvStage::OpenFromVfs(const io::Vfs& vfs, StrView vfs_path, audio::SPUSynth* audio_sink) {
    Close();
    auto src = vfs.Open(vfs_path);
    if (!src) {
        src = vfs.Open(ToLowerAscii(vfs_path));
    }
    if (!src) {
        src = vfs.Open(ToUpperAscii(vfs_path));
    }
    if (!src || !*src) {
        m_status = FmvStatus::Unavailable;
        return false;
    }
    return OpenSource(std::move(*src), audio_sink);
}

bool FmvStage::OpenSource(std::unique_ptr<io::ByteSource> source, audio::SPUSynth* audio_sink) {
    Close();
    if (!source || source->size() == 0u) {
        m_status = FmvStatus::Unavailable;
        return false;
    }
    m_source = std::move(source);
    m_player.OpenSource(*m_source, audio_sink);
    m_tick_accum = 0u;
    m_has_frame = m_player.DecodeNextFrame();
    m_status = m_has_frame ? FmvStatus::Playing : FmvStatus::Completed;
    return m_has_frame;
}

void FmvStage::Close() noexcept {
    m_player.Close();
    m_source.reset();
    m_status = FmvStatus::Idle;
    m_tick_accum = 0u;
    m_has_frame = false;
    m_cached_frame_count = std::numeric_limits<u32>::max();
    m_cached_width = 0u;
    m_cached_height = 0u;
    m_cached_size = 0u;
}

FmvStatus FmvStage::Tick(u32 pressed) noexcept {
    if (m_status != FmvStatus::Playing) {
        return m_status;
    }
    if ((pressed & kSkipInputMask) != 0u) {
        m_status = FmvStatus::Skipped;
        return m_status;
    }
    ++m_tick_accum;
    if (m_tick_accum >= m_ticks_per_frame) {
        m_tick_accum = 0u;
        if (!m_player.DecodeNextFrame()) {
            m_status = FmvStatus::Completed;
        } else {
            m_has_frame = true;
        }
    }
    return m_status;
}

void FmvStage::Render(sim::RenderFrameOutput& frame, f32 aspect_ratio, u32 layer) const {
    frame.clear_color = {0.0f, 0.0f, 0.0f, 1.0f};
    if (!m_has_frame) return;
    const auto& vf = m_player.CurrentFrame();
    if (vf.width == 0u || vf.height == 0u || vf.rgba.size() < usize{vf.width} * vf.height * kRgbaBytes) {
        return;
    }

    const ViewportCanvas c = MakeViewportCanvas(aspect_ratio);
    const u32 decoded = m_player.DecodedFrameCount();
    if (m_cached_frame_count != decoded || m_cached_width != vf.width || m_cached_height != vf.height ||
        m_cached_size != vf.rgba.size()) {
        m_scratch_slot ^= 1u;
        auto& pixels = m_frame_scratch[m_scratch_slot];
        pixels.resize(vf.rgba.size());
        std::memcpy(pixels.data(), vf.rgba.data(), vf.rgba.size());
        m_cached_frame_count = decoded;
        m_cached_width = vf.width;
        m_cached_height = vf.height;
        m_cached_size = vf.rgba.size();
    }
    const core::ByteSpan view{m_frame_scratch[m_scratch_slot]};
    frame.images.push_back({c.origin_x, c.origin_y, c.width, c.height, vf.width, vf.height, {}, layer, view});
}

} // namespace bof3::ui::title
