#include <bof3/video/surface.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <vector>

namespace {
using Byte = std::uint8_t;
using Word = std::uint32_t;
using u64 = std::uint64_t;
using bof3::video::DrawState;
using bof3::video::Region;
using bof3::video::Surface;
using bof3::video::TextureSource;
using bof3::video::View;

struct Digest {
    u64 first, second;
};

Digest checksum(std::span<const Byte> bytes) noexcept {
    u64 first = 0xcbf29ce484222325ull;
    u64 second = 0x243f6a8885a308d3ull;
    for (const Byte byte : bytes) {
        const auto value = static_cast<u64>(byte);
        first = (first ^ value) * 0x100000001b3ull;
        second = (second ^ value) * 0x9e3779b97f4a7c15ull;
        second ^= second >> 29u;
    }
    return {first, second};
}

void report(const char* label, int iterations, double total_ms, Digest sum) {
    const auto per_op = total_ms / static_cast<double>(iterations);
    std::printf("%-34s %3d x %9.3f ms  %8.4f ms/op  chk %016llx %016llx\n", label, iterations, total_ms, per_op,
                static_cast<unsigned long long>(sum.first), static_cast<unsigned long long>(sum.second));
}

template <typename Fn> double measure(int iterations, Fn&& operation) {
    for (int i = 0; i < 8; ++i) operation();
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i) operation();
    const auto stop = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(stop - start).count();
}

bool resolve_detail(void* context, std::uint32_t width, std::uint32_t height, const Word* native,
                    Word* output) noexcept {
    ++*static_cast<unsigned*>(context);
    const auto expand = [](Word c) noexcept { return ((c & 31u) << 3u) | ((c & 31u) >> 2u); };
    const std::size_t out_w = static_cast<std::size_t>(width) * 4u;
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const Word base = native[static_cast<std::size_t>(y) * width + x];
            for (std::uint32_t dy = 0; dy < 4u; ++dy) {
                for (std::uint32_t dx = 0; dx < 4u; ++dx) {
                    const Word r = ((base & 31u) + x + dx + dy) & 31u;
                    const Word g = (((base >> 8u) & 31u) + y + dy + dx) & 31u;
                    const Word b = (((base >> 16u) & 31u) + x + y + dx * 3u + dy) & 31u;
                    const std::size_t i =
                        (static_cast<std::size_t>(y) * 4u + dy) * out_w + static_cast<std::size_t>(x) * 4u + dx;
                    output[i] = expand(r) | (expand(g) << 8u) | (expand(b) << 16u) | (base & 0xff000000u);
                }
            }
        }
    }
    return true;
}

bool contains_detail(void*, std::uint32_t width, std::uint32_t height) noexcept {
    return width > 0u && height > 0u && width <= 256u && height <= 256u;
}

std::vector<Byte> pattern(int width, int height, unsigned salt) {
    const auto w = static_cast<std::size_t>(width);
    const auto count = w * static_cast<std::size_t>(height);
    std::vector<Byte> out(count * 2u);
    for (std::size_t i = 0; i < count; ++i) {
        const auto ux = static_cast<unsigned>(i % w);
        const auto uy = static_cast<unsigned>(i / w);
        const auto word = static_cast<std::uint16_t>(0x8000u | ((ux * 5u + uy * 3u + salt) & 31u) |
                                                     (((ux * 7u + uy + salt * 3u) & 31u) << 5u) |
                                                     (((ux + uy * 11u + salt * 5u) & 31u) << 10u));
        out[i * 2u] = static_cast<Byte>(word & 0xffu);
        out[i * 2u + 1u] = static_cast<Byte>(word >> 8u);
    }
    return out;
}
} // namespace

int main() {
    constexpr int kDrawIters = 32;
    constexpr int kScanIters = 16;
    constexpr int kScanFourIters = 6;
    constexpr int kCopyIters = 32;
    constexpr Region screen{0, 0, 320, 240};
    constexpr Region sprite{16, 16, 160, 120};
    constexpr Region texture_area{512, 0, 256, 256};
    constexpr Region copy_src{0, 384, 256, 96};
    constexpr Region copy_dst{512, 384, 256, 96};
    constexpr std::uint16_t page_plain = 0x0108; // 16-bit page at x=512, ABR 0.

    bool failed = false;
    const auto expect = [&failed](bool condition, const char* message) {
        if (!condition) {
            std::printf("FAIL %s\n", message);
            failed = true;
        }
    };
    const auto color_word = [](Byte r, Byte g, Byte b) -> Word {
        return static_cast<Word>(r) | (static_cast<Word>(g) << 8u) | (static_cast<Word>(b) << 16u);
    };
    const auto xy_word = [](int x, int y) -> Word { return static_cast<Word>(x) | (static_cast<Word>(y) << 16u); };
    const auto wh_word = [](int w, int h) -> Word { return static_cast<Word>(w) | (static_cast<Word>(h) << 16u); };

    const auto texture = pattern(texture_area.w, texture_area.h, 0u);
    const auto copy_data = pattern(copy_src.w, copy_src.h, 7u);
    const std::array<Word, 3> flat_packet{(0x60u << 24u) | color_word(192, 112, 48), xy_word(sprite.x, sprite.y),
                                          wh_word(sprite.w, sprite.h)};
    const std::array<Word, 3> flat_blend_packet{(0x62u << 24u) | color_word(192, 112, 48), xy_word(sprite.x, sprite.y),
                                                wh_word(sprite.w, sprite.h)};
    const std::array<Word, 4> textured_packet{(0x65u << 24u) | color_word(128, 128, 128), xy_word(sprite.x, sprite.y),
                                              0u, wh_word(sprite.w, sprite.h)};
    const std::array<Word, 4> textured_blend_packet{(0x67u << 24u) | color_word(128, 128, 128),
                                                    xy_word(sprite.x, sprite.y), 0u, wh_word(sprite.w, sprite.h)};
    const std::array<Word, 4> full_packet{(0x65u << 24u) | color_word(128, 128, 128), xy_word(screen.x, screen.y), 0u,
                                          wh_word(screen.w, screen.h)};

    Surface surface;
    surface.reset();
    DrawState state{};
    state.page = page_plain;
    surface.configure(state);
    surface.clear(Region{0, 0, bof3::video::width, bof3::video::height}, 24, 32, 48);
    expect(surface.upload(texture_area, std::span<const Byte>(texture)), "texture upload");

    std::vector<Byte> pixels(static_cast<std::size_t>(sprite.w) * static_cast<std::size_t>(sprite.h) * 2u);
    const std::span<Byte> pixel_span(pixels);
    const auto draw_bench = [&](const char* label, std::uint16_t page, std::span<const Word> packet) {
        state.page = page;
        surface.configure(state);
        surface.clear(sprite, 24, 32, 48);
        expect(surface.draw(packet) == packet.size(), label);
        expect(surface.read(sprite, pixel_span), label);
        const Digest sum = checksum(pixel_span);
        const double total = measure(kDrawIters, [&] { (void)surface.draw(packet); });
        report(label, kDrawIters, total, sum);
    };

    draw_bench("draw flat opaque rect", page_plain, std::span<const Word>(flat_packet));
    draw_bench("draw flat blend half", 0u, std::span<const Word>(flat_blend_packet));
    draw_bench("draw flat blend add", static_cast<std::uint16_t>(1u << 5u), std::span<const Word>(flat_blend_packet));
    draw_bench("draw textured opaque rect", page_plain, std::span<const Word>(textured_packet));
    struct BlendCase {
        const char* label;
        unsigned mode;
    };
    constexpr std::array<BlendCase, 4> blend_cases{{
        {"draw textured blend abr0 half", 0u},
        {"draw textured blend abr1 add", 1u},
        {"draw textured blend abr2 sub", 2u},
        {"draw textured blend abr3 addq", 3u},
    }};
    for (const BlendCase& item : blend_cases) {
        const auto page = static_cast<std::uint16_t>(static_cast<unsigned>(page_plain) | (item.mode << 5u));
        draw_bench(item.label, page, std::span<const Word>(textured_blend_packet));
    }

    std::vector<Byte> scanout(static_cast<std::size_t>(screen.w) * static_cast<std::size_t>(screen.h) * 64u);
    const auto scan_bench = [&](const char* label, const View& view, int iterations) {
        const unsigned factor = surface.scale(view.format);
        const std::size_t size = static_cast<std::size_t>(view.area.w) * static_cast<std::size_t>(view.area.h) * 4u *
                                 static_cast<std::size_t>(factor) * static_cast<std::size_t>(factor);
        expect(size <= scanout.size(), label);
        expect(surface.render(view, std::span<Byte>(scanout.data(), size)), label);
        const Digest sum = checksum(std::span<const Byte>(scanout.data(), size));
        const double total =
            measure(iterations, [&] { (void)surface.render(view, std::span<Byte>(scanout.data(), size)); });
        report(label, iterations, total, sum);
    };

    surface.unbind();
    state.page = page_plain;
    surface.configure(state);
    surface.clear(screen, 20, 30, 40);
    expect(surface.draw(full_packet) == full_packet.size(), "scanout draw");
    const View native_view{.area = screen, .enabled = true};
    expect(surface.scale() == 1u, "native scale");
    scan_bench("scanout 320x240 native", native_view, kScanIters);

    expect(surface.upload(copy_src, std::span<const Byte>(copy_data)), "copy upload");
    std::vector<Byte> copy_out(static_cast<std::size_t>(copy_dst.w) * static_cast<std::size_t>(copy_dst.h) * 2u);
    const std::span<Byte> copy_span(copy_out);
    surface.move(copy_src, static_cast<unsigned>(copy_dst.x), static_cast<unsigned>(copy_dst.y));
    expect(surface.read(copy_dst, copy_span), "copy read");
    const Digest copy_sum = checksum(copy_span);
    const double copy_total = measure(kCopyIters, [&] {
        surface.move(copy_src, static_cast<unsigned>(copy_dst.x), static_cast<unsigned>(copy_dst.y));
    });
    report("copy rect move 256x96", kCopyIters, copy_total, copy_sum);

    unsigned resolve_count = 0;
    TextureSource source{};
    source.context = &resolve_count;
    source.resolve = &resolve_detail;
    source.contains = &contains_detail;
    source.generation = 1ull;
    source.high_resolution = true;
    surface.bind(source);
    state.page = page_plain;
    surface.configure(state);
    expect(surface.scale() == 4u, "fourfold scale");
    surface.clear(screen, 20, 30, 40);
    expect(surface.draw(full_packet) == full_packet.size(), "fourfold draw");
    expect(resolve_count > 0u, "fourfold resolve callback");
    const View fourfold_view{.area = screen, .enabled = true};
    scan_bench("scanout 320x240 fourfold cb", fourfold_view, kScanFourIters);

    return failed ? 1 : 0;
}
