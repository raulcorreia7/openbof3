#pragma once

#include <bof3/types.hpp>
#include <bof3/video/texture_source.hpp>

#include <memory>
#include <span>

namespace bof3::video {

// The packet format addresses a 1024 by 512 array of little-endian 16-bit words.
// These dimensions belong to the legacy format. The host chooses its own output extent.
inline constexpr i32 width = 1024;
inline constexpr i32 height = 512;
inline constexpr usize native_bytes = width * height * 2;

struct Region {
    i32 x{}, y{}, w{}, h{};
};

struct DrawState {
    i32 left{}, top{}, right{width - 1}, bottom{height - 1};
    i32 offset_x{}, offset_y{};
    u32 window{0x0000ffff};
    u16 page{};
    bool flip_x{}, flip_y{}, dither{}, set_mask{}, check_mask{};
};

enum class DisplayFormat : u8 { Rgb555, Rgb24 };

// RGB24 uses a word-addressed origin and three packed bytes per output pixel.
struct View {
    Region area;
    DisplayFormat format{DisplayFormat::Rgb555};
    bool enabled{true};
};

// One independent command stream. Reads and snapshots expose native words. Display
// precision and the optional fourfold replacements are private to the surface.
class Surface {
public:
    Surface();
    ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    void reset() noexcept;
    void configure(const DrawState& state) noexcept;
    [[nodiscard]] u16 page() const noexcept;

    void bind(const TextureSource& source);
    // End the callback loan. Resolution and image data survive deferred presentation.
    // Use bind({}) to switch back to native resolution before the next draw.
    void unbind() noexcept;
    [[nodiscard]] bool bound() const noexcept;
    // Consume one drawing primitive. Invalid or incomplete input consumes zero
    // words and leaves both the surface and drawing state unchanged.
    [[nodiscard]] usize draw(std::span<const u32> words);

    void clear(Region rect, u8 r, u8 g, u8 b) noexcept;
    void move(Region rect, u32 x, u32 y) noexcept;
    // Transfers require an exact byte count. Origins wrap at the native extent.
    [[nodiscard]] bool upload(Region rect, std::span<const u8> bytes) noexcept;
    [[nodiscard]] bool read(Region rect, std::span<u8> bytes) const noexcept;
    [[nodiscard]] bool restore(std::span<const u8> bytes) noexcept;

    [[nodiscard]] u32 scale(DisplayFormat format = DisplayFormat::Rgb555) const noexcept;
    // Supply exactly w * h * scale(view.format)^2 tightly packed RGBA8 pixels.
    [[nodiscard]] bool render(const View& view, std::span<u8> rgba) const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace bof3::video
