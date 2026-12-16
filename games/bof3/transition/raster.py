"""Extract the pinned MIT rasterizer without its window or SDL presentation layer."""

import sys
from pathlib import Path


def raster(source: str) -> str:
    def replace(start: str, end: str, replacement: str = "") -> None:
        nonlocal source
        begin = source.index(start)
        source = source[:begin] + replacement + source[source.index(end, begin) :]

    def patch(old: str, new: str, expected: int = 1) -> None:
        nonlocal source
        if source.count(old) != expected:
            raise ValueError(f"unexpected raster source around {old!r}")
        source = source.replace(old, new)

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
    # Match the 1x polygon sampler in psx.frag.glsl. With clipped spans
    # the accumulated two-axis slope error stays below the UV tie bias.
    patch("int kFracBits = 12;", "int kFracBits = 24;")
    patch("int kOne = 1 <<", "std::int64_t kOne = 1LL <<")
    patch(
        "+ (kOne / 2) -",
        "+ (kOne / 2) + (index >= kU ? kOne / 4096 : 0) -",
    )
    # Lines have their own DDA scale in gpu_sdl3_packets.cpp.
    patch(
        "const int gradient = (b.attributes[j] - attr[j]) * kOne",
        "const auto gradient = (b.attributes[j] - attr[j]) * kLineOne",
    )
    patch(
        "((gradient * i) + (kOne / 2)) >> kFracBits",
        "static_cast<int>(((gradient * i) + kLineHalf) >> kLineFracBits)",
    )

    # A vertical Gouraud rectangle is one color ramp. Both triangles must
    # interpolate from the same edge or a half-step can leave a diagonal seam.
    patch("    int clut;", "    bool vertical_gradient{};\n    int clut;")
    patch(
        "        DrawPolygon(std::span(v).first(cmd.vertices), paint);",
        """        paint.vertical_gradient = cmd.vertices == kQuadVertices && cmd.shaded && !cmd.textured &&
            v[0].x == v[2].x && v[1].x == v[3].x && v[0].y == v[1].y && v[2].y == v[3].y &&
            v[0].attributes == v[1].attributes && v[2].attributes == v[3].attributes;
        DrawPolygon(std::span(v).first(cmd.vertices), paint);""",
    )
    patch(
        "    DispatchUntexturedTriangle(m_vram.data(), a, b, c, area, bounds, paint, st);",
        """    if (paint.vertical_gradient && a.y != bottom)
    {
        // Rotate to the lower edge without changing winding or coverage.
        std::swap(a, b.y == bottom ? b : c);
        std::swap(b, c);
    }
    DispatchUntexturedTriangle(m_vram.data(), a, b, c, area, bounds, paint, st);""",
    )

    backdrop = Path(__file__).with_name("quad.inc").read_text()
    patch("struct RasterState", backdrop + "\nstruct RasterState")
    patch(
        "    const Pixel* vram = nullptr;",
        """    const QuadBackdrop* backdrop = nullptr;
    const Pixel* vram = nullptr;""",
    )
    patch(
        "    psx::GpuRegisters m_gpu{};",
        """    QuadBackdrop m_backdrop;
    psx::GpuRegisters m_gpu{};""",
    )
    signature = "Triangle(Vertex a, Vertex b, Vertex c, const Paint& paint)"
    extended = signature[:-1] + ", const QuadBackdrop* backdrop"
    patch("void " + signature + ";", "void " + extended + " = nullptr);")
    patch("SoftwareVideo::" + signature, "SoftwareVideo::" + extended + ")")
    patch(
        "const RasterState st = MakeRasterState(paint.clut);\n    if (paint.textured)",
        """RasterState st = MakeRasterState(paint.clut);
    st.backdrop = backdrop;
    if (paint.textured)""",
    )
    patch(
        "    Triangle(corners[0],",
        """    const bool folded = m_backdrop.capture(corners, paint, m_vram.data(),
        {m_top, m_bottom, m_left, m_right});
    Triangle(corners[0],""",
    )
    patch(
        "corners.back(), paint);",
        "corners.back(), paint, folded ? &m_backdrop : nullptr);",
    )

    # Read the saved mask, but leave the first triangle intact if the second
    # one discards its texel. Opaque spans never use the backdrop.
    for name in ("DrawTexturedSpanConstV", "DrawTexturedSpan"):
        start = source.index(f"void {name}(")
        end = source.index("\n}", start)
        original = source[start:end]
        span = (
            original.replace(
                "const int check = st.check_mask;",
                """const int check = st.check_mask;
    const Pixel* background = Semi && st.backdrop
        ? st.backdrop->row(static_cast<std::size_t>(dst_row - st.vram)) : dst_row;""",
            )
            .replace("(dest & check)", "(background[x] & check)")
            .replace(
                "                ShadeAndStoreTexel<",
                """                if constexpr (Semi) dest = background[x];
                ShadeAndStoreTexel<""",
            )
        )
        if span.count("background[x]") != 2 or span.count("st.backdrop->row") != 1:
            raise ValueError(f"unexpected textured span in {name}")
        patch(original, span)
    return source[: source.index("void ExpandScanoutRow15(")] + "}\n}\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(raster(Path(sys.argv[1]).read_text()))
