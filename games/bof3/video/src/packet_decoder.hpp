// SPDX-License-Identifier: MIT
// Adapted from the Enhanced software renderer and BOF3 Player.
// Copyright (c) 2026 Raúl Correia and BOF3 contributors. See docs/notices/bof3-player.txt.
#pragma once

#include "raster_state.hpp"

#include <optional>

namespace bof3::video::detail {

enum class Shape : std::uint8_t {
    Polygon,
    Line,
    Rectangle,
};

struct Command {
    Shape shape;
    bool shaded;
    bool textured;
    unsigned line_count;
    unsigned vertices;
};

inline Command decode_command(Word code) {
    Command cmd{.shape = Shape::Polygon, .shaded = false, .textured = false, .line_count = 0U, .vertices = 0U};
    if ((code & kShapeMask) == kShapeLine) {
        cmd.shape = Shape::Line;
    } else if ((code & kShapeMask) == kShapeRectangle) {
        cmd.shape = Shape::Rectangle;
    }
    cmd.shaded = cmd.shape != Shape::Rectangle && (code & kShadedBit) != 0U;
    cmd.textured = cmd.shape != Shape::Line && (code & kTexturedBit) != 0U;
    cmd.line_count = ((code >> kPolylineShift) & kTwoBitField) + 1U;
    if (cmd.shape == Shape::Rectangle) {
        cmd.vertices = 1U;
    } else if (cmd.shape == Shape::Line) {
        cmd.vertices = std::max(2U, cmd.line_count);
    } else {
        cmd.vertices = (code & kQuadBit) != 0U ? kQuadVertices : kTriangleVertices;
    }
    return cmd;
}

inline unsigned vertex_word_count(const Command& cmd) {
    return 1U + cmd.vertices + (cmd.textured ? cmd.vertices : 0U) + (cmd.shaded ? cmd.vertices - 1U : 0U);
}

struct Primitive {
    Shape shape{};
    Paint paint{};
    std::array<Vertex, kQuadVertices> vertices{};
    std::size_t vertex_count{};
    std::size_t word_count{};
    std::uint16_t page{};
    int width{};
    int height{};
};

// Check the entire packet before allowing it to change the current texture page.
inline std::optional<Primitive> decode_primitive(std::span<const Word> words, const DrawState& state) {
    if (words.empty()) return std::nullopt;
    const auto opcode = words.front() >> kOpcodeShift;
    if (opcode < 0x20u || opcode >= 0x80u) return std::nullopt;
    const auto cmd = decode_command(opcode);
    const auto vertex_words = vertex_word_count(cmd);
    if (vertex_words > words.size()) return std::nullopt;

    const bool raw = cmd.textured && (opcode & kRawBit) != 0U;
    Primitive result{.shape = cmd.shape,
                     .paint = {.textured = cmd.textured,
                               .raw = raw,
                               .semi = (opcode & kSemiBit) != 0U,
                               .dither = state.dither && cmd.shape != Shape::Rectangle && !raw &&
                                         (cmd.shape == Shape::Line || cmd.textured || cmd.shaded),
                               .shaded = cmd.shaded,
                               .clut = 0},
                     .vertices = {},
                     .vertex_count = cmd.vertices,
                     .word_count = vertex_words,
                     .page = state.page};
    if (cmd.shape == Shape::Rectangle) {
        const int size = kRectSizes[(opcode >> kRectSizeShift) & kTwoBitField];
        if (size != 0) {
            result.width = size;
            result.height = size;
        } else {
            if (vertex_words == words.size()) return std::nullopt;
            const Word dimensions = words[result.word_count++];
            result.width = static_cast<int>(dimensions & kRectWidthMask);
            result.height = static_cast<int>((dimensions >> kHalfShift) & kRectHeightMask);
        }
    }
    if (cmd.shape == Shape::Line && cmd.line_count > 1u) {
        if (vertex_words == words.size() || (words[vertex_words] & 0xf000f000u) != 0x50005000u) return std::nullopt;
        ++result.word_count;
    }

    Word rgb = words[0];
    std::size_t at = 1;
    for (unsigned i = 0; i < cmd.vertices; ++i) {
        if (i != 0U && cmd.shaded) {
            rgb = words[at++];
        }
        const Word xy = words[at++];
        const Word uv = cmd.textured ? words[at++] : 0U;
        if (cmd.textured && i == 0U) {
            result.paint.clut = static_cast<int>(uv >> kHalfShift);
        }
        if (cmd.textured && i == 1U) {
            result.page = static_cast<std::uint16_t>((uv >> kHalfShift) & kTexpageBits);
        }
        result.vertices[i] = {coordinate(xy) + state.offset_x,
                              coordinate(xy >> kHalfShift) + state.offset_y,
                              {static_cast<int>(rgb & kByteMask), static_cast<int>((rgb >> kByteBits) & kByteMask),
                               static_cast<int>((rgb >> kHalfShift) & kByteMask), static_cast<int>(uv & kByteMask),
                               static_cast<int>((uv >> kByteBits) & kByteMask)}};
    }
    return result;
}

} // namespace bof3::video::detail
