"""Patch pinned movie.cpp for retail skip policy and OpenBOF3's shared MDEC decoder."""

import sys
from pathlib import Path


def movie(source: str) -> str:
    def replace_exact(target: str, replacement: str) -> None:
        nonlocal source
        if source.count(target) != 1:
            raise ValueError(f"Expected exactly one occurrence of {target!r}")
        source = source.replace(target, replacement, 1)

    def replace_range(start: str, end: str, replacement: str) -> None:
        nonlocal source
        begin = source.index(start)
        source = source[:begin] + replacement + source[source.index(end, begin) :]

    replace_exact('#include "console/psyq/libpress.h"\n', '#include "mdec.hpp"\n')
    replace_range(
        "constexpr std::size_t kRunLevelWords =",
        "constexpr int kClearWidth =",
        """constexpr int kScreenWidth = 320;
constexpr int kScreenHeight = 240;
constexpr int kRgb24Width = kScreenWidth * 3 / 2;
constexpr std::size_t kFrameWords = static_cast<std::size_t>(kRgb24Width * kScreenHeight / 2);
""",
    )
    replace_range(
        "struct MovieDecoder\n",
        "void PaceStreamStart(",
        """struct MovieDecoder
{
    std::array<DISPENV, 2> env{};
    std::array<std::uint32_t, kFrameWords> rgb24{};
    std::size_t page = 0;

    void Init(bool is_pal)
    {
        InitMovieDisplay(env, is_pal);
        ResetCallback();
    }

    bool DecodeAndPresent(FrameBuffer& frame, std::uint32_t last_frame)
    {
        const auto decoded = bof3::legacy::MdecDecoder::decode_rgb24(
            std::as_bytes(std::span<const std::uint8_t>(frame.bytes.data(), frame.size)),
            kScreenWidth, kScreenHeight, std::as_writable_bytes(std::span<std::uint32_t>(rgb24)));
        if (!decoded)
        {
            core::Log::Error("movie", "MDEC decode failed on frame {}: {}", frame.number,
                             decoded.error());
            return false;
        }
        RECT rect{0, static_cast<std::int16_t>(page == 0U ? 0 : kScreenHeight), kRgb24Width,
                  kScreenHeight};
        LoadImage(&rect, rgb24.data());
        DrawSync(0);
        VSync(kVSyncsPerFrame);
        PutDispEnv(&env[page]);
        page ^= 1U;
        return frame.number < last_frame;
    }
};

""",
    )
    replace_exact(
        "constexpr std::uint32_t kSkipButtons = PADstart | PADRdown;",
        "constexpr std::uint32_t kSkipButtons = PADstart;",
    )
    return source


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(movie(Path(sys.argv[1]).read_text()))
