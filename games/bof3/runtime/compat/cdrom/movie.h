#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <memory>

namespace psx {

class IDiscSource;

inline constexpr u32 kDefaultLogoLastFrame = 0xDCu;
inline constexpr u8 kDefaultLogoAudioFile = 1u;
inline constexpr u8 kDefaultLogoAudioChannel = 1u;
inline constexpr u32 kMovieFrameWidth = 320u;
inline constexpr u32 kMovieFrameHeight = 240u;

struct LogoMovieSpec {
    StrView exe_path{};
    StrView path;
    u32 sectors = 0u;
    bool is_pal = false;
    u32 last_frame = kDefaultLogoLastFrame;
    u8 audio_file = kDefaultLogoAudioFile;
    u8 audio_channel = kDefaultLogoAudioChannel;
};

struct MovieFrameView {
    const u8* rgba8 = nullptr;
    u32 width = 0u;
    u32 height = 0u;
    u32 frame_number = 0u;
    bool active = false;
};

// Suspended game fibers can be discarded without unwinding. The console owns the decoder and frame queue.
class MoviePlayback {
public:
    MoviePlayback();
    ~MoviePlayback();
    void Reset() noexcept;

private:
    struct State;
    std::unique_ptr<State> m_state;

    friend MovieFrameView LatestMovieFrame() noexcept;
    friend void ClearLatestMovieFrame() noexcept;
    friend bool PlayLogoMovie(IDiscSource& disc, const LogoMovieSpec& spec);
};

// Returns the latest decoded RGBA8 movie frame (zero-allocation, valid until ClearLatestMovieFrame).
[[nodiscard]] MovieFrameView LatestMovieFrame() noexcept;
void ClearLatestMovieFrame() noexcept;

bool PlayLogoMovie(IDiscSource& disc, const LogoMovieSpec& spec);

} // namespace psx
