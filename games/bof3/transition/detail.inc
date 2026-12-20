// Display color follows the native draw order and mask checks. Texture reads,
// framebuffer reads and snapshots continue to see the original console pixels.
inline void shade_solid_detail(Pixel& dest, bool semi, int r, int g, int b, const RasterState& st) noexcept {
    if (!st.detail) return;
    auto& block = st.detail[&dest - st.vram];
    if (!semi) block.active = false;
    else if (block.active)
        for (auto& sample : block.pixels) sample = BlendRgb(st.blend_mode, sample, r, g, b, st.set_mask);
}

inline const DetailPixels* detail_at(const RasterState& st, int u, int v) noexcept {
    const auto& region = st.replacement->region;
    const auto x = ((u & st.keep_u) | st.set_u) - region.u;
    const auto y = ((v & st.keep_v) | st.set_v) - region.v;
    if (x < 0 || y < 0 || x >= region.w || y >= region.h) return nullptr;
    const auto index = static_cast<std::size_t>(y * region.w + x);
    return st.replacement->pixels[index] ? &st.replacement->detail[index] : nullptr;
}

// Project the sixteen sample centers through the same UV planes as the parent
// pixel. Keep silhouettes and STP at native coverage, including cutout edges.
inline Pixel detail_sample(const RasterState& st, const SpanUv& uv, const DetailPixels& center, int i) noexcept {
    const int dx = (i % 4) * 2 - 3;
    const int dy = (i / 4) * 2 - 3;
    const auto u = static_cast<int>((uv.u + (uv.u_dx * dx + uv.u_dy * dy) / 8) >> (kFracBits - 2));
    const auto v = static_cast<int>((uv.v + (uv.v_dx * dx + uv.v_dy * dy) / 8) >> (kFracBits - 2));
    const auto* block = detail_at(st, u >> 2, v >> 2);
    return (block ? *block : center)[(v & 3) * 4 + (u & 3)];
}

template <bool Raw, bool Semi, bool Dither>
inline void shade_detail(Pixel& dest, Pixel texel, int r, int g, int b, int dither, const RasterState& st,
                         const SpanUv& uv) noexcept {
    const auto offset = static_cast<std::size_t>(&dest - st.vram);
    auto& block = st.detail[offset];
    const auto* source = st.replacement ? detail_at(st, static_cast<int>(uv.u >> kFracBits),
                                                    static_cast<int>(uv.v >> kFracBits)) : nullptr;
    const bool blend = Semi && (texel & kMask);
    if (blend && st.backdrop) block = st.backdrop->detail[offset - st.backdrop->first_row];
    if (!source && !(blend && block.active)) {
        block.active = false;
        return;
    }
    if (blend && !block.active) block.pixels.fill(dest);
    block.active = true;
    const bool aligned = uv.u_dx == kOne && uv.v_dy == kOne && !uv.v_dx && !uv.u_dy;
    for (int i = 0; i < 16; ++i) {
        Pixel sample = texel;
        if (source) {
            const Pixel color = aligned ? (*source)[i] : detail_sample(st, uv, *source, i);
            sample = static_cast<Pixel>((color & ~kMask) | (texel & kMask));
        }
        ShadeAndStoreTexel<Raw, Semi, Dither>(block.pixels[i], sample, r, g, b, dither, st);
    }
}
