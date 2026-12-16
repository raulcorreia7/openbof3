#include <bof3/field_controls.hpp>

#include "session_field.h"
#include "session_walk.h"
#include "walk_cells.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

using Step = bof3::WalkStep;

int session_walk_hook(int x, int y, WalkHook scenario, WalkHook fallback) {
    return session_field_controls().walk.test(x, y, scenario, fallback);
}

WalkDecision session_walk(unsigned terrain, unsigned facing, unsigned rate, int wide, int camera) {
    // The original hooks may suspend. Never borrow the world's controls across a dispatch.
    const auto walk = session_field_controls().walk;
    const Step::Attempt attempt{static_cast<Step::Terrain>(terrain), static_cast<Step::Facing>(facing), rate, wide != 0,
                                camera != 0};
    constexpr Step::Effects effects{[](unsigned ticks, unsigned distance, bool skip) {
                                        if (ticks > std::numeric_limits<unsigned char>::max() ||
                                            distance > static_cast<unsigned>(std::numeric_limits<int>::max()))
                                            return Step::Hit::Blocked;
                                        return static_cast<Step::Hit>(walk_project(ticks, distance, skip));
                                    },
                                    [](bool stage) {
                                        const auto h = walk_height(stage);
                                        return Step::Height{h.floor, h.actor, h.step != 0};
                                    },
                                    [](bool stage) {
                                        const auto link = walk_link(stage);
                                        return Step::Link{link.found != 0, link.leader != 0};
                                    },
                                    walk_read_floor,
                                    [] { return walk_set_palette() != 0; },
                                    [](bool sound) { walk_play_exit(sound); }};
    const auto result = walk.advance(walk.rules, attempt, effects);
    const auto action = result.action == Step::Action::Interrupted ? 255u : static_cast<unsigned>(result.action);
    using enum Step::Entry;
    return {action,
            result.entry == Immediate || result.entry == Walking,
            result.entry == Walking,
            result.entry == Ladder,
            result.entry == Passage,
            result.stop_camera,
            result.restore_facing};
}

namespace {
bool representable(double value) {
    return std::isfinite(value) && value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max();
}
} // namespace

WalkSpeed session_walk_velocity(unsigned facing, unsigned rate, int wide, int dx, int dy) {
    constexpr double scale = 65536.;
    const auto& field = session_field_controls();
    const auto plan = field.velocity.plan(field.walk.rules, static_cast<Step::Facing>(facing), rate, wide != 0,
                                          dx / scale, dy / scale);
    const auto x = plan.dx * scale;
    const auto y = plan.dy * scale;
    if (!plan.ticks || plan.ticks > std::numeric_limits<unsigned char>::max() || !representable(x) || !representable(y))
        return {};
    return {static_cast<int>(x), static_cast<int>(y), plan.ticks};
}

int session_walk_scroll(int leader, int locked) {
    return session_field_controls().velocity.scroll(leader != 0, locked != 0);
}

int session_walk_rise(int delta, unsigned ticks) {
    // The actor record stores a whole vertical displacement, truncated toward zero.
    const auto rise = session_field_controls().velocity.rise(delta, ticks);
    return representable(rise) ? static_cast<int>(rise) : 0;
}

int session_walk_retry(int delta) {
    const auto& velocity = session_field_controls().velocity;
    return velocity.retry(delta, velocity.retry_rise);
}

namespace {
using Cells = bof3::WalkCells;
using Kind = Cells::Kind;

// A classified sample has stricter meanings than an authored map tile.
// Ledge and ladder samples are exact codes. Only layers and exits retain variants.
enum : std::uint8_t { Blocked = 0x10, Layer = 0x20, Ledge = 0x70, Exit = 0xa0, Ladder = 0xb0, Missing = 0xff };
constexpr unsigned family = 0xf0;
constexpr unsigned variant = 0x0f;

constexpr Cells::Cell decode_walk_cell(unsigned code) noexcept {
    if (code == Missing) return {Kind::Blocked};
    if (code == Ledge) return {Kind::Ledge};
    if (code == Ladder) return {Kind::Ladder};
    if ((code & family) == Layer) return {Kind::Layer, code & variant};
    if ((code & family) == Exit) return {Kind::Exit, code & variant};
    return {Kind::Floor};
}

constexpr unsigned encode_walk_cell(Cells::Cell result) noexcept {
    switch (result.kind) {
    case Kind::Floor:
        return 0;
    case Kind::Layer:
        return Layer;
    case Kind::Ledge:
        return Ledge;
    case Kind::Ladder:
        return Ladder;
    case Kind::Exit:
        if (result.variant > variant) return Blocked;
        return Exit | result.variant;
    default:
        return Blocked;
    }
}
} // namespace

unsigned walk_cells(const unsigned char* scratch, unsigned size, const unsigned char* slots, unsigned count, int wide,
                    int straight) {
    std::array<Cells::Cell, 5> samples;
    if (count > samples.size()) return Blocked;
    unsigned n = 0;
    while (n < count && slots[n]) {
        if (slots[n] >= size) return Blocked;
        samples[n] = decode_walk_cell(scratch[slots[n]]);
        ++n;
    }
    const auto width = wide ? Cells::Width::Wide : Cells::Width::Single;
    return encode_walk_cell(session_field_controls().cells.evaluate(std::span{samples}.first(n), width, straight != 0));
}

unsigned walk_cell_action(unsigned cell) {
    return static_cast<unsigned>(session_field_controls().cells.action(cell & variant));
}

unsigned walk_blocked_facing(unsigned center, unsigned horizontal, unsigned vertical) {
    using Turn = Cells::Turn;
    static_assert(static_cast<unsigned>(Turn::Keep) == WALK_KEEP && static_cast<unsigned>(Turn::Stop) == WALK_STOP &&
                  static_cast<unsigned>(Turn::SnapHorizontal) == WALK_HORIZONTAL &&
                  static_cast<unsigned>(Turn::SnapVertical) == WALK_VERTICAL &&
                  static_cast<unsigned>(Turn::Clockwise) == WALK_CLOCKWISE);
    const auto blocked = [](unsigned code) { return code == Blocked || code == Layer; };
    return static_cast<unsigned>(
        session_field_controls().cells.resolve(blocked(center), blocked(horizontal), blocked(vertical)));
}
