#include <bof3/types.hpp>
#include <bof3/video/surface.hpp>

#include "bench_support.hpp"
#include "scene_workloads.hpp"

#include <array>
#include <span>
#include <vector>

namespace {
using namespace bof3::video::bench;

bool resolve_detail(void* context, u32 width, u32 height, const Word* native, Word* output) noexcept {
    ++*static_cast<u32*>(context);
    const auto expand = [](Word c) noexcept { return ((c & 31u) << 3u) | ((c & 31u) >> 2u); };
    const usize out_w = static_cast<usize>(width) * 4u;
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const Word base = native[static_cast<usize>(y) * width + x];
            for (u32 dy = 0; dy < 4u; ++dy) {
                for (u32 dx = 0; dx < 4u; ++dx) {
                    const Word r = ((base & 31u) + x + dx + dy) & 31u;
                    const Word g = (((base >> 8u) & 31u) + y + dy + dx) & 31u;
                    const Word b = (((base >> 16u) & 31u) + x + y + dx * 3u + dy) & 31u;
                    const usize i = (static_cast<usize>(y) * 4u + dy) * out_w + static_cast<usize>(x) * 4u + dx;
                    output[i] = expand(r) | (expand(g) << 8u) | (expand(b) << 16u) | (base & 0xff000000u);
                }
            }
        }
    }
    return true;
}

bool contains_detail(void*, u32 width, u32 height) noexcept {
    return width > 0u && height > 0u && width <= 256u && height <= 256u;
}

std::array<Word, 4> full_screen_packet() {
    return {(0x65u << 24u) | color_word(128, 128, 128), xy_word(kScreen.x, kScreen.y), 0u,
            wh_word(kScreen.w, kScreen.h)};
}

// Ends the borrowed resolve loan before its callback context is destroyed.
class ScopedTextureBinding {
    Surface& surface_;

public:
    ScopedTextureBinding(Surface& surface, const TextureSource& source) : surface_(surface) { surface_.bind(source); }
    ~ScopedTextureBinding() { surface_.unbind(); }
    ScopedTextureBinding(const ScopedTextureBinding&) = delete;
    ScopedTextureBinding& operator=(const ScopedTextureBinding&) = delete;
};

void run_draw_workloads(Surface& surface, DrawState& state, Checks& checks) {
    state.page = kPagePlain;
    surface.configure(state);
    surface.clear(Region{0, 0, bof3::video::width, bof3::video::height}, 24, 32, 48);
    const auto texture = pattern(kTextureArea.w, kTextureArea.h, 0u);
    checks.expect(surface.upload(kTextureArea, std::span<const Byte>(texture)), "texture upload");

    const std::array<Word, 3> flat_packet{(0x60u << 24u) | color_word(192, 112, 48), xy_word(kSprite.x, kSprite.y),
                                          wh_word(kSprite.w, kSprite.h)};
    const std::array<Word, 3> flat_blend_packet{(0x62u << 24u) | color_word(192, 112, 48),
                                                xy_word(kSprite.x, kSprite.y), wh_word(kSprite.w, kSprite.h)};
    const std::array<Word, 4> textured_packet{(0x65u << 24u) | color_word(128, 128, 128), xy_word(kSprite.x, kSprite.y),
                                              0u, wh_word(kSprite.w, kSprite.h)};
    const std::array<Word, 4> textured_blend_packet{(0x67u << 24u) | color_word(128, 128, 128),
                                                    xy_word(kSprite.x, kSprite.y), 0u, wh_word(kSprite.w, kSprite.h)};

    std::vector<Byte> pixels(static_cast<usize>(kSprite.w) * static_cast<usize>(kSprite.h) * 2u);
    const std::span<Byte> pixel_span(pixels);
    const auto draw_bench = [&](const char* label, u16 page, std::span<const Word> packet) {
        state.page = page;
        surface.configure(state);
        surface.clear(kSprite, 24, 32, 48);
        checks.expect(surface.draw(packet) == packet.size(), label);
        checks.expect(surface.read(kSprite, pixel_span), label);
        const Digest sum = checksum(pixel_span);
        const f64 total = measure(kDrawIters, [&] { (void)surface.draw(packet); });
        report(label, kDrawIters, total, sum);
    };

    draw_bench("draw flat opaque rect", kPagePlain, std::span<const Word>(flat_packet));
    draw_bench("draw flat blend half", 0u, std::span<const Word>(flat_blend_packet));
    draw_bench("draw flat blend add", static_cast<u16>(1u << 5u), std::span<const Word>(flat_blend_packet));
    draw_bench("draw textured opaque rect", kPagePlain, std::span<const Word>(textured_packet));
    struct BlendCase {
        const char* label;
        u32 mode;
    };
    constexpr std::array<BlendCase, 4> blend_cases{{
        {"draw textured blend abr0 half", 0u},
        {"draw textured blend abr1 add", 1u},
        {"draw textured blend abr2 sub", 2u},
        {"draw textured blend abr3 addq", 3u},
    }};
    for (const BlendCase& item : blend_cases) {
        const auto page = static_cast<u16>(static_cast<u32>(kPagePlain) | (item.mode << 5u));
        draw_bench(item.label, page, std::span<const Word>(textured_blend_packet));
    }
}

void scan_benchmark(Surface& surface, std::span<Byte> scanout, Checks& checks, const char* label, const View& view,
                    i32 iterations) {
    const u32 factor = surface.scale(view.format);
    const usize size = static_cast<usize>(view.area.w) * static_cast<usize>(view.area.h) * 4u *
                       static_cast<usize>(factor) * static_cast<usize>(factor);
    checks.expect(size <= scanout.size(), label);
    const std::span<Byte> target = scanout.first(size);
    checks.expect(surface.render(view, target), label);
    const Digest sum = checksum(target);
    const f64 total = measure(iterations, [&] { (void)surface.render(view, target); });
    report(label, iterations, total, sum);
}

void run_scanout_workloads(Surface& surface, DrawState& state, Checks& checks, std::span<Byte> scanout) {
    const std::array<Word, 4> full_packet = full_screen_packet();
    surface.unbind();
    state.page = kPagePlain;
    surface.configure(state);
    surface.clear(kScreen, 20, 30, 40);
    checks.expect(surface.draw(full_packet) == full_packet.size(), "scanout draw");
    checks.expect(surface.scale() == 1u, "native scale");
    const View native_view{.area = kScreen, .enabled = true};
    scan_benchmark(surface, scanout, checks, "scanout 320x240 native", native_view, kScanIters);
    const View rgb24_view{.area = kScreen, .format = DisplayFormat::Rgb24, .enabled = true};
    scan_benchmark(surface, scanout, checks, "scanout 320x240 rgb24", rgb24_view, kScanIters);
}

void run_copy_workload(Surface& surface, Checks& checks) {
    const auto copy_data = pattern(kCopySource.w, kCopySource.h, 7u);
    checks.expect(surface.upload(kCopySource, std::span<const Byte>(copy_data)), "copy upload");
    std::vector<Byte> copy_out(static_cast<usize>(kCopyTarget.w) * static_cast<usize>(kCopyTarget.h) * 2u);
    const std::span<Byte> copy_span(copy_out);
    const auto move_copy = [&] {
        surface.move(kCopySource, static_cast<u32>(kCopyTarget.x), static_cast<u32>(kCopyTarget.y));
    };
    move_copy();
    checks.expect(surface.read(kCopyTarget, copy_span), "copy read");
    const Digest copy_sum = checksum(copy_span);
    const f64 copy_total = measure(kCopyIters, move_copy);
    report("copy rect move 256x96", kCopyIters, copy_total, copy_sum);
}

void run_fourfold_workload(Surface& surface, DrawState& state, Checks& checks, std::span<Byte> scanout) {
    const std::array<Word, 4> full_packet = full_screen_packet();
    u32 resolve_count = 0;
    TextureSource source{};
    source.context = &resolve_count;
    source.resolve = &resolve_detail;
    source.contains = &contains_detail;
    source.generation = 1ull;
    source.high_resolution = true;
    {
        const ScopedTextureBinding binding(surface, source);
        state.page = kPagePlain;
        surface.configure(state);
        checks.expect(surface.scale() == 4u, "fourfold scale");
        surface.clear(kScreen, 20, 30, 40);
        checks.expect(surface.draw(full_packet) == full_packet.size(), "fourfold draw");
        checks.expect(resolve_count > 0u, "fourfold resolve callback");
        const View fourfold_view{.area = kScreen, .enabled = true};
        scan_benchmark(surface, scanout, checks, "scanout 320x240 fourfold cb", fourfold_view, kScanFourIters);
    }
}
} // namespace

int main() {
    Surface surface;
    surface.reset();
    DrawState state{};
    Checks checks;
    run_draw_workloads(surface, state, checks);
    std::vector<Byte> scanout(static_cast<usize>(kScreen.w) * static_cast<usize>(kScreen.h) * 64u);
    run_scanout_workloads(surface, state, checks, scanout);
    run_copy_workload(surface, checks);
    run_scene_workloads(checks);
    run_fourfold_workload(surface, state, checks, scanout);
    return checks.failed ? 1 : 0;
}
