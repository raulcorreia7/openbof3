"""Extract the pinned MIT rasterizer without its window or SDL presentation layer."""

import sys
from pathlib import Path


def raster(source: str) -> str:
    def replace(start: str, end: str, replacement: str = "") -> None:
        nonlocal source
        begin = source.index(start)
        source = source[:begin] + replacement + source[source.index(end, begin) :]

    replace('#include "platform/video/video.h"', "#include <algorithm>")
    replace(
        "SimdKernels SelectSimdKernels()",
        "const SimdKernels& ActiveSimdKernels()",
        """
constexpr SimdKernels SelectSimdKernels() noexcept
{
    return {"scalar", &ShadeFlatSpanScalar, &ExpandRow15Scalar};
}

""",
    )
    # Match the normalized GPU conversion more closely than bit repetition.
    replace(
        "    return (channel << kColorDropBits)",
        "\n}",
        "    return (channel * 255U + 15U) / 31U;",
    )
    source = source.replace("public IHostVideo", "public psx::IVideo")
    replace(
        "    bool Open(SDL_Window",
        "    void Reset()",
        """    float aspect() const;
    void rgba(std::span<std::uint8_t> pixels) const;
""",
    )
    replace("    bool Scanout();", "    [[nodiscard]] Word DisplayPixel24")
    replace(
        "    std::unique_ptr<SDL_Renderer",
        "    std::array<Pixel, psx::kCanonicalVramWidth",
    )
    replace("bool SoftwareVideo::Open(SDL_Window", "Word SoftwareVideo::DisplayPixel24")
    return source[: source.index("void ExpandScanoutRow15(")] + "}\n}\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(raster(Path(sys.argv[1]).read_text()))
