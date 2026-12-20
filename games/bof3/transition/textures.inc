// Enhanced keys use replicated five-bit channels and STP in the alpha byte.
Word texture_rgba(Pixel source) {
    const auto expand = [](Word x) { return ((x & 31u) << 3) | ((x & 31u) >> 2); };
    return expand(source) | (expand(source >> 5) << 8) | (expand(source >> 10) << 16) |
           (source & kMask ? 0xff000000u : 0u);
}

// The machine reads back native VRAM. Filter each 4x4 footprint before shading
// so draw masks, semi-transparency and subsequent framebuffer reads still agree.
Pixel filtered_texel(Word source, const Word* block, int stride) {
    if (!source) return 0;
    unsigned r{}, g{}, b{};
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            const Word p = block[y * stride + x];
            r += p & 255u;
            g += (p >> 8) & 255u;
            b += (p >> 16) & 255u;
        }
    }
    const auto channel = [](unsigned sum) { return (sum * 31 + 2040) / 4080; };
    const unsigned color = channel(r) | (channel(g) << 5) | (channel(b) << 10);
    // Zero is a hole. Keep unmasked black distinguishable from a discarded pixel.
    return static_cast<Pixel>((source >> 24) ? color | kMask : std::max(color, 1u));
}

// Source pixels have bit-replicated RGB channels. Dropping the low bits
// recovers the exact original word, even for masked black.
Pixel texture_color(Word rgba) noexcept {
    return static_cast<Pixel>(((rgba >> 3) & 31u) | ((rgba >> 6) & 0x3e0u) | ((rgba >> 9) & 0x7c00u));
}

void unpack_detail(DetailPixels& out, const Word* block, int stride, Pixel mask) noexcept {
    for (int v = 0; v < 4; ++v)
        for (int u = 0; u < 4; ++u) out[v * 4 + u] = static_cast<Pixel>(texture_color(block[v * stride + u]) | mask);
}

struct TextureRegion {
    int u{}, v{}, w{}, h{};
    bool operator==(const TextureRegion&) const = default;
};

bool default_window(const RasterState& st) {
    return st.keep_u == kColorMax && st.keep_v == kColorMax && st.set_u == 0 && st.set_v == 0;
}

TextureRegion align_region(int min_u, int max_u, int min_v, int max_v, int depth) {
    const bool wrap_u = (max_u - min_u >= 255) || ((min_u & ~255) != (max_u & ~255));
    const bool wrap_v = (max_v - min_v >= 255) || ((min_v & ~255) != (max_v & ~255));
    int u0 = 0, u1 = 255, v0 = 0, v1 = 255;
    if (!wrap_u) {
        u0 = min_u & 255;
        u1 = max_u & 255;
    }
    if (!wrap_v) {
        v0 = min_v & 255;
        v1 = max_v & 255;
    }
    const int tpw = 1 << (kDepth16 - depth);
    const int x0 = u0 / tpw;
    const int x1 = u1 / tpw + 1;
    return {x0 * tpw, v0, (x1 - x0) * tpw, v1 - v0 + 1};
}

TextureRegion window_region(const RasterState& st) {
    const int min_u = st.set_u;
    const int max_u = st.set_u | st.keep_u;
    const int min_v = st.set_v;
    const int max_v = st.set_v | st.keep_v;
    const int tpw = 1 << (kDepth16 - st.depth);
    const int x0 = min_u / tpw;
    const int x1 = max_u / tpw + 1;
    return {x0 * tpw, min_v, (x1 - x0) * tpw, max_v - min_v + 1};
}

// GPU packets unwrap a UV axis that crosses the 256-texel seam before keys and
// rasterization agree. Keep the same rule when a polygon spans the seam.
void unwrap_polygon_uv(std::span<Vertex> corners, const RasterState& st) {
    if (corners.empty()) return;
    const auto unwrap_axis = [&](std::size_t attribute, bool horizontal, int mask) {
        if (mask != kColorMax) return;
        int raw_min = corners[0].attributes[attribute];
        int raw_max = raw_min;
        for (const auto& corner : corners) {
            raw_min = std::min(raw_min, corner.attributes[attribute]);
            raw_max = std::max(raw_max, corner.attributes[attribute]);
        }
        const int raw_span = raw_max - raw_min;
        if (raw_span <= 128) return;

        int pos_min = horizontal ? corners[0].x : corners[0].y;
        int pos_max = pos_min;
        int wrap_min = 512;
        int wrap_max = 0;
        for (const auto& corner : corners) {
            const int pos = horizontal ? corner.x : corner.y;
            pos_min = std::min(pos_min, pos);
            pos_max = std::max(pos_max, pos);
            const int raw = corner.attributes[attribute];
            const int unwrapped = raw < 128 ? raw + 256 : raw;
            wrap_min = std::min(wrap_min, unwrapped);
            wrap_max = std::max(wrap_max, unwrapped);
        }
        const int wrap_span = wrap_max - wrap_min;
        const int pos_span = pos_max - pos_min;
        if (wrap_span == 1 && pos_span > 2) return;
        const bool accept = wrap_span < raw_span &&
            (wrap_span <= 128 || std::abs(wrap_span - pos_span) < std::abs(raw_span - pos_span));
        if (!accept) return;

        for (auto& corner : corners) {
            if (corner.attributes[attribute] < 128) corner.attributes[attribute] += 256;
        }
    };
    unwrap_axis(kU, true, st.keep_u);
    unwrap_axis(kV, false, st.keep_v);
}

bool sprite_quad_flags(std::span<const Vertex> corners, int depth, bool& flipped_u) {
    if (corners.size() != kQuadVertices) return false;
    const auto& a = corners[0];
    const auto& b = corners[1];
    const auto& c = corners[2];
    const auto& d = corners[3];
    const int dx = b.x - a.x, dy = c.y - a.y;
    const int du = b.attributes[kU] - a.attributes[kU], dv = c.attributes[kV] - a.attributes[kV];
    if (a.x != c.x || b.x != d.x || a.y != b.y || c.y != d.y || dx == 0 || dy <= 0 ||
        a.attributes[kU] != c.attributes[kU] || b.attributes[kU] != d.attributes[kU] ||
        a.attributes[kV] != b.attributes[kV] || c.attributes[kV] != d.attributes[kV])
        return false;

    // Projected paletted cells retain exclusive trailing UVs up to 15/8 scale.
    const auto cell = [](int pixels, int texels) {
        return texels > 0 && texels <= 32 && texels % 8 == 0 && pixels * 8 <= texels * 15;
    };
    if ((std::abs(dx) != std::abs(du) || dy != dv) &&
        (depth == kDepth16 || !cell(std::abs(dx), std::abs(du)) || !cell(dy, dv)))
        return false;
    flipped_u = (dx > 0) != (du > 0);
    return true;
}

TextureRegion polygon_region(std::span<const Vertex> corners, const RasterState& st) {
    if (!default_window(st)) return window_region(st);
    if (corners.empty()) return {};
    int min_u = corners[0].attributes[kU];
    int max_u = min_u;
    int min_v = corners[0].attributes[kV];
    int max_v = min_v;
    for (const auto& corner : corners) {
        min_u = std::min(min_u, corner.attributes[kU]);
        max_u = std::max(max_u, corner.attributes[kU]);
        min_v = std::min(min_v, corner.attributes[kV]);
        max_v = std::max(max_v, corner.attributes[kV]);
    }
    bool flipped_u = false;
    if (sprite_quad_flags(corners, st.depth, flipped_u)) {
        const int sprite_min = min_u + (flipped_u ? 1 : 0);
        const int sprite_max = max_u - (flipped_u ? 0 : 1);
        const int sprite_max_v = max_v - 1;
        if (sprite_min >= 0 && min_v >= 0 && sprite_max <= kColorMax && sprite_max_v <= kColorMax) {
            const int w = sprite_max - sprite_min + 1;
            const int h = sprite_max_v - min_v + 1;
            if (w > 0 && h > 0) return {sprite_min, min_v, w, h};
        }
    }
    return align_region(min_u, max_u, min_v, max_v, st.depth);
}

struct TextureEntry {
    TextureRegion region;
    int depth{};
    std::vector<Pixel> source, pixels;
    std::vector<DetailPixels> detail;

    // Compare the packed words and palette, including after a draw or upload
    // inside the same tick. Cache misses as well as successful replacements.
    bool unchanged(const RasterState& st, TextureRegion area) {
        const int shift = kDepth16 - st.depth;
        const int left = area.u >> shift;
        const int width = ((area.u + area.w - 1) >> shift) + 1 - left;
        const int palette = st.depth == kDepth4 ? 16 : st.depth == kDepth8 ? 256 : 0;
        bool same = region == area && depth == st.depth;
        region = area;
        depth = st.depth;
        source.resize(static_cast<std::size_t>(width * area.h + palette));
        Pixel* out = source.data();
        const auto append = [&](const Pixel* row, int size) {
            if (same && !std::equal(row, row + size, out)) same = false;
            if (!same) std::copy_n(row, size, out);
            out += size;
        };
        for (int y = 0; y < area.h; ++y) append(st.vram + (st.page_y + area.v + y) * kWidth + st.page_x + left, width);
        const int first = std::min(palette, kWidth - st.clut_x);
        append(st.clut_base, first);
        append(st.clut_row, palette - first);
        return same;
    }
};

struct TextureOverrides {
    bof3::SessionTextures bindings{};
    std::uint64_t generation{};
    // Polygons and sprites alternate on the same page, origin and CLUT; keep
    // their covering rectangles in separate slots so neither invalidates the other.
    std::array<TextureEntry, 64> polygons;
    std::array<TextureEntry, 64> sprites;
    std::vector<Word> native, scaled;
    std::vector<DetailBlock> detail;
    std::vector<DetailBlock> transfer_row;

    DetailBlock* surface() noexcept { return detail.empty() ? nullptr : detail.data(); }

    void reset_detail() noexcept {
        for (auto& block : detail) block.active = false;
    }

    void bind(bof3::SessionTextures next) {
        bindings = next;
        const bool changed = next.high_resolution != (surface() != nullptr);
        if (!changed && (next.generation ? next.generation == generation : !next.resolve)) return;
        if (next.high_resolution) {
            if (changed) {
                transfer_row.resize(kWidth);
                detail.resize(kWidth * kHeight);
            } else {
                reset_detail();
            }
        } else if (changed) {
            std::vector<DetailBlock>().swap(detail);
            std::vector<DetailBlock>().swap(transfer_row);
            for (auto& entry : polygons) entry.detail = std::vector<DetailPixels>{};
            for (auto& entry : sprites) entry.detail = std::vector<DetailPixels>{};
        }
        generation = next.generation;
        for (auto& entry : polygons) entry.region = {};
        for (auto& entry : sprites) entry.region = {};
    }

    const TextureEntry* lookup(RasterState st, TextureRegion area, bool polygon = false) {
        if (st.page_x + (64 << st.depth) > kWidth) return nullptr;
        if (!default_window(st)) {
            area = window_region(st);
        } else if (area.w <= 0 || area.h <= 0 || area.u < 0 || area.v < 0 ||
                   area.u + area.w > 256 || area.v + area.h > 256) {
            if (area.w <= 0 || area.h <= 0) return nullptr;
            area = align_region(area.u, area.u + area.w - 1, area.v, area.v + area.h - 1, st.depth);
        }
        if (area.w <= 0 || area.h <= 0 || area.u < 0 || area.v < 0 || area.u + area.w > 256 ||
            area.v + area.h > 256)
            return nullptr;
        if (bindings.contains &&
            !bindings.contains(bindings.context, static_cast<std::uint32_t>(area.w),
                               static_cast<std::uint32_t>(area.h)))
            return nullptr;

        const auto page = static_cast<unsigned>((st.page_x >> 6) + (st.page_y >> 4));
        const auto palette = static_cast<unsigned>((st.clut_row - st.vram) / kWidth + (st.clut_x >> 4));
        const auto origin = static_cast<unsigned>((area.u >> 2) * 7 + (area.v >> 2) * 13);
        const auto key = page + (st.depth == kDepth16 ? 0u : palette);
        auto& entry = polygon ? polygons[(key + origin) % polygons.size()]
                              : sprites[(key + origin) % sprites.size()];
        if (entry.unchanged(st, area)) return entry.pixels.empty() ? nullptr : &entry;

        st.keep_u = st.keep_v = kColorMax;
        st.set_u = st.set_v = 0;
        native.resize(static_cast<std::size_t>(area.w * area.h));
        DispatchDepth(st, [&]<int Depth>() {
            auto out = native.begin();
            for (int y = 0; y < area.h; ++y)
                for (int x = 0; x < area.w; ++x) *out++ = texture_rgba(SampleTexel<Depth>(st, area.u + x, area.v + y));
        });
        if (scaled.size() < native.size() * 16) scaled.resize(native.size() * 16);
        if (!bindings.resolve(bindings.context, area.w, area.h, native.data(), scaled.data())) {
            entry.pixels.clear();
            return nullptr;
        }
        entry.pixels.resize(native.size());
        if (bindings.high_resolution) entry.detail.resize(native.size());
        for (int y = 0; y < area.h; ++y) {
            for (int x = 0; x < area.w; ++x) {
                const auto i = static_cast<std::size_t>(y * area.w + x);
                const auto* block = scaled.data() + y * area.w * 16 + x * 4;
                if (!bindings.high_resolution) {
                    entry.pixels[i] = filtered_texel(native[i], block, area.w * 4);
                    continue;
                }
                // Native coverage and blend mode belong to the unmodified texture.
                const Pixel mask = (native[i] >> 24) ? kMask : 0;
                entry.pixels[i] = static_cast<Pixel>(texture_color(native[i]) | mask);
                unpack_detail(entry.detail[i], block, area.w * 4, mask);
            }
        }
        return &entry;
    }
};
