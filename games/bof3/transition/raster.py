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
    unsigned display_scale() const { return textures.detail.empty() || m_gpu.display_rgb24 ? 1u : 4u; }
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
    textures = Path(__file__).with_name("textures.inc").read_text()
    entries, overrides = textures.split("struct TextureOverrides")
    patch("#include <algorithm>", "#include <bof3/session.hpp>\n#include <algorithm>")
    patch("struct Paint\n", "struct TextureEntry;\nstruct Paint\n")
    patch(
        "    bool vertical_gradient{};",
        "    const TextureEntry* replacement{};\n    bool vertical_gradient{};",
    )
    patch(
        "    const QuadBackdrop* backdrop = nullptr;",
        "    const TextureEntry* replacement{};\n    const QuadBackdrop* backdrop = nullptr;",
    )
    patch("int FloorDiv(", entries + "int FloorDiv(")
    patch(
        "class SoftwareVideo final",
        "struct TextureOverrides" + overrides + "\nclass SoftwareVideo final",
    )
    patch(
        "    float aspect() const;",
        "    TextureOverrides textures;\n    float aspect() const;",
    )
    # Select the replacement sampler once per primitive. Native inner loops
    # keep the original depth specializations, including SIMD spans.
    patch(
        "template <typename Fn> void DispatchDepth(int depth, Fn&& fn)\n{",
        """constexpr int kReplacement = -1;
template <typename Fn> void DispatchDepth(const RasterState& st, Fn&& fn)
{
    if (st.replacement) {
        fn.template operator()<kReplacement>();
        return;
    }
    const int depth = st.depth;""",
    )
    patch("    DispatchDepth(\n        st.depth,", "    DispatchDepth(\n        st,", 2)
    patch(
        "    const int u = (u_raw & st.keep_u) | st.set_u;",
        """    const int u = (u_raw & st.keep_u) | st.set_u;
    if constexpr (Depth == kReplacement) {
        const auto& area = st.replacement->region;
        const int x = u - area.u;
        const int y = static_cast<int>((tex_row - st.vram) / kWidth) - st.page_y - area.v;
        if (x >= 0 && x < area.w && y >= 0 && y < area.h)
            return st.replacement->pixels[static_cast<std::size_t>(y * area.w + x)];
        if (st.depth == kDepth4) return SampleTexelRow<kDepth4>(st, tex_row, u_raw);
        if (st.depth == kDepth8) return SampleTexelRow<kDepth8>(st, tex_row, u_raw);
    }""",
    )
    patch(
        "    const RasterState st = MakeRasterState(paint.clut);\n    if (!paint.textured)",
        "    RasterState st = MakeRasterState(paint.clut);\n    if (!paint.textured)",
    )
    patch(
        "    DrawTexturedRect(a, b, paint, st);",
        """    if (textures.bindings.resolve) {
        // DrawTexturedRect starts a flipped column at u+1 and steps down.
        const int u = a.attributes[kU] + (m_gpu.tex_flip_x ? 2 - w : 0);
        const int v = a.attributes[kV] - (m_gpu.tex_flip_y ? h - 1 : 0);
        st.replacement = textures.lookup(st, {u, v, w, h});
    }
    DrawTexturedRect(a, b, paint, st);""",
    )
    patch(
        "    st.backdrop = backdrop;",
        "    st.backdrop = backdrop;\n    st.replacement = paint.replacement;",
    )
    patch(
        "        DrawPolygon(std::span(v).first(cmd.vertices), paint);",
        """        if (paint.textured && textures.bindings.resolve) {
            const auto state = MakeRasterState(paint.clut);
            auto candidate = v;
            const auto corners = std::span(candidate).first(cmd.vertices);
            unwrap_polygon_uv(corners, state);
            paint.replacement = textures.lookup(state, polygon_region(corners, state), true);
            // Unknown keys must leave the native interpolation untouched.
            if (paint.replacement) v = candidate;
        }
        DrawPolygon(std::span(v).first(cmd.vertices), paint);""",
    )
    # Detail is private to the display. Keep the original depth specializations
    # and bulk writes for runs without a Studio display profile.
    patch(
        "    std::int64_t v_dx;", "    std::int64_t v_dx;\n    std::int64_t u_dy, v_dy;"
    )
    patch(
        ".v_dx = v_plane.dx};",
        ".v_dx = v_plane.dx, .u_dy = u_plane.dy, .v_dy = v_plane.dy};",
    )
    patch(
        "    const QuadBackdrop* backdrop = nullptr;",
        "    DetailBlock* detail{};\n    const QuadBackdrop* backdrop = nullptr;",
    )
    patch(
        "MakeRasterState(int clut) const noexcept",
        "MakeRasterState(int clut) noexcept",
        2,
    )
    patch(
        "        .vram = m_vram.data(),",
        "        .detail = textures.surface(),\n        .vram = m_vram.data(),",
    )
    patch(
        "{m_top, m_bottom, m_left, m_right});",
        "{m_top, m_bottom, m_left, m_right}, textures.surface());",
    )
    patch(
        "struct ColorPlanes",
        Path(__file__).with_name("detail.inc").read_text() + "\nstruct ColorPlanes",
    )
    patch(
        "if (st.check_mask == 0)\n        {\n            DrawFlat",
        "if (!st.detail && st.check_mask == 0)\n        {\n            DrawFlat",
    )
    shade = """                ShadeAndStoreTexel<Raw, Semi, Dither>(
                    dest, texel, ColorChannelAt<Shaded>(color.r), ColorChannelAt<Shaded>(color.g),
                    ColorChannelAt<Shaded>(color.b), DitherAt<Dither>(dither_row, x), st);"""
    patch(
        shade,
        shade.replace("ShadeAndStoreTexel", "if (st.detail) shade_detail").replace(
            ", st);", ", st, uv);"
        )
        + "\n"
        + shade,
        2,
    )
    patch(
        "const Pixel* tex_row, int u, int du,",
        "const Pixel* tex_row, int u, int du, bool flip_y,",
    )
    patch("tex_row, u0, du,", "tex_row, u0, du, flip_y,")
    shade_rect = "            ShadeAndStoreTexel<Raw, Semi, false>(dest, texel, attr[0], attr[1], attr[2], 0, st);"
    patch(
        shade_rect,
        """            if (st.detail) {
                const auto v = (tex_row - st.vram) / kWidth - st.page_y;
                shade_detail<Raw, Semi, false>(dest, texel, attr[0], attr[1], attr[2], 0, st,
                    {u * kOne + kOne / 2, du * kOne, v * kOne + kOne / 2, 0, 0, flip_y ? -kOne : kOne});
            }
"""
        + shade_rect,
    )

    # Every successful write replaces or blends its display block, even when
    # the old and new native colors happen to match.
    patch(
        "Pixel solid, int check_mask) noexcept\n{",
        """Pixel solid, const RasterState& st) noexcept
{
    const int check_mask = st.check_mask;
    if (st.detail) {
        auto* blocks = st.detail + (row - st.vram);
        for (int x = start; x <= end; ++x)
            if ((row[x] & check_mask) == 0) blocks[x].active = false;
    }""",
    )
    patch("solid, st.check_mask);", "solid, st);", 2)
    for statement, dest, semi in (
        ("StoreUntexturedPixel<Semi>(dest, r5, g5, b5, st);", "dest", "Semi"),
        ("dest = paint.semi ? BlendRgb", "dest", "paint.semi"),
        ("dst_row[x] = BlendRgb", "dst_row[x]", "true"),
    ):
        patch(
            statement,
            f"shade_solid_detail({dest}, {semi}, r5, g5, b5, st);\n    " + statement,
        )
    for statement in ("m_vram.fill(0);", "core::CopyLe16ToNative(vram_in, m_vram);"):
        patch(statement, statement + "\n    textures.reset_detail();")
    for statement in (
        "std::fill_n(row + rx, rect.w, color);",
        "std::memcpy(row + rx, bytes, row_bytes);",
    ):
        patch(
            statement,
            statement
            + """
            if (auto* detail = textures.surface())
                for (int i = 0; i < rect.w; ++i) detail[(row - m_vram.data()) + rx + i].active = false;""",
        )
    patch(
        "m_vram[Address(rect.x + x, rect.y + y)] = color;",
        """const auto index = Address(rect.x + x, rect.y + y);
            m_vram[index] = color;
            if (auto* detail = textures.surface()) detail[index].active = false;""",
    )
    patch(
        "p = static_cast<Pixel>(value | m_set);",
        """p = static_cast<Pixel>(value | m_set);
            if (auto* detail = textures.surface()) detail[Address(x, y)].active = false;""",
    )
    patch(
        "std::memmove(dst_row, src_row, row_bytes);",
        """std::memmove(dst_row, src_row, row_bytes);
            if (auto* detail = textures.surface())
                std::memmove(detail + (dst_row - m_vram.data()), detail + (src_row - m_vram.data()),
                             static_cast<std::size_t>(width) * sizeof(DetailBlock));""",
    )
    patch(
        "std::array<Pixel, psx::kCanonicalVramWidth> row{};",
        """auto& blocks = textures.transfer_row;
    std::array<Pixel, psx::kCanonicalVramWidth> row{};""",
    )
    patch(
        "row[static_cast<std::size_t>(i)] = m_vram[Address(rect.x + i, rect.y + j)];",
        """const auto index = Address(rect.x + i, rect.y + j);
            row[static_cast<std::size_t>(i)] = m_vram[index];
            if (auto* detail = textures.surface()) blocks[i] = detail[index];""",
    )
    patch(
        "Write(dst_x + i, dst_y + j, row[static_cast<std::size_t>(i)]);",
        """const auto index = Address(dst_x + i, dst_y + j);
            if ((m_vram[index] & m_check) == 0) {
                Write(dst_x + i, dst_y + j, row[static_cast<std::size_t>(i)]);
                if (auto* detail = textures.surface()) detail[index] = blocks[i];
            }""",
    )
    return source[: source.index("void ExpandScanoutRow15(")] + "}\n}\n"


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(raster(Path(sys.argv[1]).read_text()))
