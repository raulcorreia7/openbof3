#pragma once

#include <bof3/game_state.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include "draw.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3 {

[[nodiscard]] inline u32 actor_index(StrView name, u32 fallback) {
    constexpr std::array<StrView, 7> names{"Ryu", "Nina", "Rei", "Teepo", "Momo", "Peco", "Garr"};
    const auto* const it = std::ranges::find(names, name);
    return it == names.end() ? fallback : static_cast<u32>(it - names.begin());
}

inline void draw_actor(engine::sim::RenderFrameOutput& frame, Vec2 feet, f32 height, f32 aspect, u32 index,
                       bool facing_left, u32 layer, f32 stride = 0.0f) {
    // Three groups of poses from the catalog: rest, left step and right step.
    constexpr usize actors_per_pose = 9;
    usize pose = index;
    if (stride < -0.5f) pose += actors_per_pose;
    if (stride > 0.5f) pose += 2 * actors_per_pose;
    if (index < actors_per_pose && index < frame.sprites.size()) {
        const bool available = pose < frame.sprites.size() && !frame.sprites[pose].rgba.empty();
        const auto& sprite = frame.sprites[available ? pose : index];
        if (!sprite.rgba.empty() && sprite.height != 0u) {
            const f32 width = height / aspect * static_cast<f32>(sprite.width) / static_cast<f32>(sprite.height);
            const f32 w = facing_left ? width : -width;
            const f32 y = feet.y - height * (1.0f + 0.045f * std::abs(stride));
            frame.images.push_back(
                {feet.x - w * 0.5f, y, w, height, sprite.width, sprite.height, {}, layer, sprite.rgba});
            return;
        }
    }

    // Built-in art for the developer map without a disc, or for actors with no corresponding sprite.
    // Batch runs of equal palette indices into rectangles.
    constexpr std::array<StrView, 22> traveler{
        "      00  00     ", "    0034004300   ", "  0034434343330  ", "  02343333323330 ", " 023333233233320 ",
        "  0223332332220  ", "  0232255235500  ", "  022255055050   ", "  065565055050   ", "   06265555550   ",
        "  00022566660    ", " 01988887770     ", " 077778899780    ", "   01178598a80   ", "   0711898a110   ",
        "   0650aaab560   ", "   0550111100    ", "    00777a780    ", "     0aa00aa0    ", "     0bb00bb00   ",
        "    0bba00baaa0  ", "    00000000000  "};
    constexpr std::array<StrView, 15> bulb{
        "         00      ", "   000  040 000  ", "   043003403430  ", "    0333433320   ", "     02233220    ",
        "    0099887700   ", "   099988888770  ", "  09988888888770 ", "  08888880880870 ", "  07888880880870 ",
        "  07788888988770 ", "   077778877770  ", "    0077777700   ", "     0aa000aa0   ", "     0000 0000   "};
    // Shadow, midtone and highlight for hair and clothing.
    constexpr std::array<std::array<u32, 6>, 9> colors{{{0x15426a, 0x167bb2, 0x58ddff, 0x973432, 0xef643a, 0xffb055},
                                                        {0xb97538, 0xffc251, 0xffef91, 0xb03d69, 0xf17899, 0xffd9ea},
                                                        {0x743c26, 0xe48628, 0xffcc48, 0x206559, 0x43ac89, 0x97ffbe},
                                                        {0x593379, 0xb476e3, 0xecaaff, 0x305193, 0x639ec3, 0xa2e7fa},
                                                        {0x963c5b, 0xe66991, 0xffacca, 0xb38c31, 0xfbd875, 0xfffddb},
                                                        {0x267740, 0x5bc54e, 0xadf373, 0xb77746, 0xffe399, 0xfff9d1},
                                                        {0x813331, 0xbc5f41, 0xff985b, 0x453260, 0x8879b7, 0xcbbeef},
                                                        {0x5f3427, 0x8c5841, 0xf5ae63, 0x0b646c, 0x17a495, 0x87f6d2},
                                                        {0x6a483d, 0xc3a17a, 0xffebb2, 0x643a73, 0xae6f90, 0xffb495}}};
    const auto& scheme = colors[index % colors.size()];
    const auto tint = [](u32 rgb) { return Vec4{(rgb >> 16u) & 255u, (rgb >> 8u) & 255u, rgb & 255u, 255u} / 255.0f; };
    const std::array<Vec4, 12> palette{tint(0x171731),  tint(0x303358),  tint(scheme[0]), tint(scheme[1]),
                                       tint(scheme[2]), tint(0xffda9b),  tint(0xb76747),  tint(scheme[3]),
                                       tint(scheme[4]), tint(scheme[5]), tint(0x704132),  tint(0xe4a952)};
    const f32 dy = height / static_cast<f32>(traveler.size());
    const f32 dx = dy / aspect;
    const auto rows = index == 5u ? Span<const StrView>{bulb} : Span<const StrView>{traveler};
    f32 y = feet.y - (static_cast<f32>(rows.size()) + std::abs(stride)) * dy;
    for (usize i = 0; i < rows.size(); ++i) {
        const StrView row = rows[i];
        for (usize col = 0; col < row.size();) {
            const char pixel = row[col];
            const usize first = col;
            do {
                ++col;
            } while (col < row.size() && row[col] == pixel);
            if (pixel == ' ') continue;
            const auto ink = static_cast<usize>(pixel >= 'a' ? pixel - 'a' + 10 : pixel - '0');
            const f32 offset = static_cast<f32>(facing_left ? row.size() - col : first) - 8.5f;
            const f32 step = (i + 4u >= rows.size() && first >= 8u) ? stride : 0.0f;
            rect(frame, feet.x + (offset + step) * dx, y, static_cast<f32>(col - first) * dx, dy, palette[ink], layer);
        }
        y += dy;
    }
}

} // namespace bof3
