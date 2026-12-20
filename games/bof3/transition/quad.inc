using DetailPixels = std::array<Pixel, 16>;

// Only pixels touched by a replacement need a separate display footprint.
struct DetailBlock {
    DetailPixels pixels{};
    bool active{};
};

// Enhanced's software blend pass samples one destination for both triangles.
// Only a folded textured translucent quad can cover the same pixel twice.
struct QuadBackdrop {
    std::vector<Pixel> pixels;
    std::vector<DetailBlock> detail;
    std::size_t first_row{};

    bool capture(std::span<const Vertex> corners, const Paint& paint, const Pixel* vram, SpanBounds clip,
                 const DetailBlock* blocks) {
        if (!paint.textured || !paint.semi || corners.size() != kQuadVertices) return false;
        const auto& b = corners[1];
        const auto& c = corners[2];
        const auto& d = corners[3];
        const auto side = [&](const Vertex& p) { return (c.x - b.x) * (p.y - b.y) - (c.y - b.y) * (p.x - b.x); };
        const int first = side(corners.front());
        const int last = side(d);
        if (!first || !last || (first < 0) != (last < 0)) return false;

        // Only the second triangle needs the original mask and background.
        const int top = std::max(clip.y0, std::min({b.y, c.y, d.y}));
        const int bottom = std::min(clip.y1, std::max({b.y, c.y, d.y}));
        const int left = std::max(clip.left, std::min({b.x, c.x, d.x}));
        const int right = std::min(clip.right, std::max({b.x, c.x, d.x}));
        if (top > bottom || left > right) return false;
        first_row = static_cast<std::size_t>(top) * kWidth;
        const auto required = static_cast<std::size_t>(bottom - top + 1) * kWidth;
        if (pixels.size() < required) pixels.resize(required);
        if (blocks && detail.size() < required) detail.resize(required);
        for (std::size_t row = 0; row < required; row += kWidth) {
            std::copy_n(vram + first_row + row + left, right - left + 1, pixels.data() + row + left);
            if (blocks) std::copy_n(blocks + first_row + row + left, right - left + 1, detail.data() + row + left);
        }
        return true;
    }

    const Pixel* row(std::size_t offset) const noexcept { return pixels.data() + (offset - first_row); }
};
