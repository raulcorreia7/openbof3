#include <bof3/field_triggers.hpp>
#include <bof3/mine_triggers.hpp>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

namespace bof3 {
namespace {

constexpr u64 flag_bit(u32 bit) noexcept {
    return u64{1} << bit;
}

constexpr u8 facing_bit(u32 facing) noexcept {
    return static_cast<u8>(1u << (facing & 7u));
}

// Facing bitmasks matching the retail 8-way direction indices (0..7).
constexpr u8 kFacingAny = 0xffu;
constexpr u8 kFacingNotDown = static_cast<u8>(~(facing_bit(4) | facing_bit(5) | facing_bit(6)));
constexpr u8 kFacingGe3 =
    static_cast<u8>(facing_bit(3) | facing_bit(4) | facing_bit(5) | facing_bit(6) | facing_bit(7));
constexpr u8 kFacingSea = static_cast<u8>(facing_bit(0) | facing_bit(6) | facing_bit(7));
constexpr u8 kFacingNotSea = static_cast<u8>(~kFacingSea);
constexpr u8 kFacingLe2 = static_cast<u8>(facing_bit(0) | facing_bit(1) | facing_bit(2));
constexpr u8 kFacingNotLeft = static_cast<u8>(~(facing_bit(0) | facing_bit(6) | facing_bit(7)));

constexpr bool extra_matches(TriggerExtraRule rule, const TriggerContext& ctx) noexcept {
    switch (rule) {
    case TriggerExtraRule::None:
        return true;
    case TriggerExtraRule::RequireGarr:
        return ctx.has_garr;
    case TriggerExtraRule::RequireNoGarr:
        return !ctx.has_garr;
    case TriggerExtraRule::RequireFlameChrysm:
        return ctx.has_flame_chrysm;
    case TriggerExtraRule::RequireNoFlameChrysm:
        return !ctx.has_flame_chrysm;
    case TriggerExtraRule::RequireColonyEvent45:
        return ctx.colony_event_45;
    case TriggerExtraRule::RequireOasisSand:
        return ctx.on_oasis_sand;
    case TriggerExtraRule::RequireDreamEvent7a:
        return ctx.dream_event_7a;
    case TriggerExtraRule::RequireNoStationEvent81:
        return !ctx.station_event_81;
    case TriggerExtraRule::RequireCurrentStepNot8:
        return ctx.current_step != 8u;
    case TriggerExtraRule::RequireEventFlags5And6:
        return (ctx.event_flags & (flag_bit(5) | flag_bit(6))) == (flag_bit(5) | flag_bit(6));
    case TriggerExtraRule::RequireNotEventFlags5And6:
        return (ctx.event_flags & (flag_bit(5) | flag_bit(6))) != (flag_bit(5) | flag_bit(6));
    }
    return false;
}

std::vector<FieldTrigger> build_chapter_triggers() {
    std::vector<FieldTrigger> list;
    list.reserve(128);
    u32 order = 0;
    const auto add = [&](FieldTrigger t) {
        t.priority = order++;
        list.push_back(t);
    };

    using R = AxisRange;
    using P = TriggerPhase;
    using E = TriggerExtraRule;

    // SCENA00 uses the same columns and conditions as the campaign's step handler.
    for (const auto& rule : MineTriggers::defaults) {
        add({.chapter = 0,
             .area = rule.area,
             .phase = P::Step,
             .x = R::cell(rule.column),
             .required_flags = rule.required ? flag_bit(rule.flag) : 0u,
             .forbidden_flags = rule.required ? 0u : flag_bit(rule.flag),
             .required_room = rule.room,
             .effect = {.scene = rule.effect.scene,
                        .blocks_step = rule.effect.blocks_step,
                        .script_active = rule.effect.script_active}});
    }

    // --- SCENA01: Cedar Woods, Bunyan's Cabin, Mt. Glaus ---
    add({.chapter = 1,
         .area = 10,
         .phase = P::Step,
         .x = R::exact(105.5f),
         .y = R::half_open(6.0f, 8.0f),
         .forbidden_flags = flag_bit(28),
         .effect = {.scene = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 7,
         .phase = P::Step,
         .x = R::exact_or(1.0f, 0.5f),
         .y = R::closed(19.0f, 21.5f),
         .forbidden_flags = flag_bit(27),
         .effect = {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 7,
         .phase = P::Step,
         .x = R::closed(21.0f, 22.5f),
         .y = R::exact_or(1.0f, 0.5f),
         .forbidden_flags = flag_bit(27),
         .effect = {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 7,
         .phase = P::Step,
         .x = R::exact_or(39.0f, 39.5f),
         .y = R::closed(24.0f, 25.5f),
         .forbidden_flags = flag_bit(27),
         .effect = {.scene = 11, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 8,
         .phase = P::Step,
         .x = R::exact(84.5f),
         .y = R::half_open(28.0f, 30.0f),
         .forbidden_flags = flag_bit(6),
         .effect = {.scene = 21, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 8,
         .phase = P::Step,
         .x = R::closed(85.5f, 86.5f),
         .y = R::closed(28.0f, 29.5f),
         .required_flags = flag_bit(6),
         .forbidden_flags = flag_bit(5),
         .effect = {.warp_area = 8,
                    .warp_pos = {52.0f, 23.5f},
                    .warp_facing = 0x83u,
                    .blocks_step = true,
                    .script_active = true}});
    add({.chapter = 1,
         .area = 19,
         .phase = P::Step,
         .x = R::closed(26.0f, 28.5f),
         .y = R::closed(26.0f, 29.5f),
         .required_flags = flag_bit(27),
         .forbidden_flags = flag_bit(2),
         .effect = {.scene = 3, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 19,
         .phase = P::Step,
         .x = R::exact(22.0f),
         .y = R::closed(12.0f, 13.5f),
         .required_flags = flag_bit(2),
         .forbidden_flags = flag_bit(3),
         .effect = {.scene = 3, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 23,
         .phase = P::Step,
         .x = R::closed(72.0f, 73.5f),
         .y = R::closed(12.5f, 13.5f),
         .forbidden_flags = flag_bit(10),
         .effect = {.warp_area = 23,
                    .warp_pos = {24.0f, 24.0f},
                    .warp_facing = 0x82u,
                    .blocks_step = true,
                    .script_active = true}});
    add({.chapter = 1,
         .area = 22,
         .phase = P::Step,
         .x = R::closed(81.0f, 82.0f),
         .y = R::closed(31.5f, 32.0f),
         .required_flags = flag_bit(12),
         .forbidden_flags = flag_bit(13),
         .effect = {
             .sub_step = 8, .warp_area = 22, .warp_pos = {5.5f, 20.0f}, .warp_facing = 0x80u, .blocks_step = true}});
    add({.chapter = 1,
         .area = 22,
         .phase = P::Step,
         .x = R::exact_or(2.5f, 48.0f),
         .y = R::closed(7.0f, 8.5f),
         .required_flags = flag_bit(12) | flag_bit(13),
         .forbidden_flags = flag_bit(15),
         .effect = {.sub_step = 11,
                    .warp_area = 22,
                    .warp_pos = {69.0f, 11.5f},
                    .warp_facing = 0x81u,
                    .blocks_step = true,
                    .script_active = true}});
    add({.chapter = 1,
         .area = 22,
         .phase = P::Step,
         .x = R::exact(61.0f),
         .y = R::closed(10.0f, 11.5f),
         .required_flags = flag_bit(12) | flag_bit(13) | flag_bit(15),
         .forbidden_flags = flag_bit(18) | flag_bit(16),
         .effect = {.sub_step = 18, .blocks_step = true, .script_active = true}});
    add({.chapter = 1,
         .area = 96,
         .phase = P::Step,
         .x = R::exact_or(1.0f, 1.5f),
         .y = R::closed(17.0f, 18.5f),
         .effect = {.set_flag = 24}});
    add({.chapter = 1,
         .area = 8,
         .phase = P::CellInteract,
         .x = R::cell_range(50, 51),
         .y = R::cell(22),
         .required_flags = flag_bit(3),
         .forbidden_flags = flag_bit(4),
         .facing_mask = facing_bit(7),
         .effect = {.scene = 5, .blocks_step = true, .script_active = true}});

    // --- SCENA02: McNeil Manor ---
    add({.chapter = 2,
         .area = 3,
         .phase = P::Step,
         .x = R::closed(85.5f, 86.5f),
         .y = R::closed(28.0f, 29.5f),
         .required_flags = flag_bit(0x1f),
         .forbidden_flags = flag_bit(0x20),
         .effect = {.scene = 0x15,
                    .sub_step = 5,
                    .warp_area = 3,
                    .warp_pos = {51.0f, 20.0f},
                    .warp_facing = 0x81u,
                    .blocks_step = true,
                    .script_active = true}});
    add({.chapter = 2,
         .area = 15,
         .phase = P::Step,
         .x = R::closed(54.0f, 55.5f),
         .y = R::greater_than(81.0f),
         .forbidden_flags = flag_bit(0x19),
         .effect = {.scene = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(52.0f, 53.5f),
         .y = R::exact(8.0f),
         .required_flags = flag_bit(0x32),
         .forbidden_flags = flag_bit(7),
         .effect = {.scene = 8, .sub_step = 0, .warp_area = 26, .warp_pos = {7.0f, 13.0f}, .warp_facing = 0x80u}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(52.0f, 53.5f),
         .y = R::exact(8.0f),
         .required_flags = flag_bit(0x32) | flag_bit(7) | flag_bit(0x34),
         .forbidden_flags = flag_bit(0x35),
         .effect = {.scene = 8, .sub_step = 5, .warp_area = 26, .warp_pos = {7.0f, 13.0f}, .warp_facing = 0x81u}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(5.0f, 9.0f),
         .y = R::greater_than(15.0f),
         .required_flags = flag_bit(0x34),
         .forbidden_flags = flag_bit(0x35),
         .required_room = 1,
         .effect = {.scene = 8, .sub_step = 6, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(29.0f, 32.0f),
         .y = R::exact_or(50.0f, 50.5f),
         .required_flags = flag_bit(7),
         .forbidden_flags = flag_bit(0x34),
         .effect = {.scene = 9, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::exact_or(53.0f, 53.5f),
         .y = R::closed(76.0f, 77.5f),
         .effect = {.scene = 6, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(37.0f, 39.5f),
         .y = R::exact_or(76.0f, 76.5f),
         .effect = {.scene = 0x19, .sub_step = 0x0f, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(48.0f, 50.0f),
         .y = R::exact_or(42.0f, 41.5f),
         .forbidden_flags = flag_bit(0x2f),
         .effect = {.scene = 0x1a, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::closed(49.0f, 50.0f),
         .y = R::exact_or(37.0f, 36.5f),
         .forbidden_flags = flag_bit(0x30),
         .effect = {.scene = 0x1a, .sub_step = 0x0f, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::exact_or(59.0f, 59.5f),
         .y = R::closed(38.0f, 41.5f),
         .forbidden_flags = flag_bit(0x30),
         .effect = {.scene = 0x1a, .sub_step = 0x14, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::exact_or(41.5f, 42.5f),
         .y = R::closed(80.0f, 84.0f),
         .forbidden_flags = flag_bit(0x24) | flag_bit(0x25),
         .required_script_var1 = 0,
         .effect = {.scene = 0x18, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::exact_or(41.5f, 42.5f),
         .y = R::closed(80.0f, 84.0f),
         .required_flags = flag_bit(0x25),
         .forbidden_flags = flag_bit(0x24),
         .required_script_var1 = 0,
         .effect = {.scene = 0x18, .sub_step = 0x0a, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 26,
         .phase = P::Step,
         .x = R::exact_or(41.5f, 42.5f),
         .y = R::closed(80.0f, 84.0f),
         .forbidden_flags = flag_bit(0x24),
         .required_script_var1 = 1,
         .effect = {.scene = 0x18, .sub_step = 0x14, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::exact_or(39.5f, 40.5f),
         .y = R::closed(37.0f, 39.5f),
         .effect = {.scene = 0x1b, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::closed(27.0f, 28.5f),
         .y = R::exact(28.5f),
         .forbidden_flags = flag_bit(0x0f),
         .required_party_size = 2,
         .effect = {.scene = 0x0a, .blocks_step = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::closed(23.5f, 24.5f),
         .y = R::closed(37.0f, 39.5f),
         .forbidden_flags = flag_bit(0x10),
         .effect = {.scene = 0x0a, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::closed(9.0f, 11.5f),
         .y = R::closed(64.0f, 65.5f),
         .forbidden_flags = flag_bit(0x11),
         .effect = {.scene = 0x0c, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::exact(13.5f),
         .y = R::half_open(3.0f, 5.0f),
         .forbidden_flags = flag_bit(0x13),
         .effect = {.scene = 0x0d, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::closed(57.0f, 59.5f),
         .y = R::closed(72.0f, 73.0f),
         .forbidden_flags = flag_bit(0x14),
         .effect = {.scene = 0x0e, .blocks_step = true, .script_active = true}});
    add({.chapter = 2,
         .area = 27,
         .phase = P::Step,
         .x = R::exact(32.5f),
         .y = R::closed(52.0f, 53.5f),
         .forbidden_flags = flag_bit(0x18),
         .effect = {.scene = 0x0f, .sub_step = 0x0a, .blocks_step = true}});
    add({.chapter = 2,
         .area = 28,
         .phase = P::Step,
         .x = R::exact_or(35.0f, 35.5f),
         .y = R::closed(95.0f, 96.0f),
         .forbidden_flags = flag_bit(0x19),
         .effect = {.scene = 0x11, .blocks_step = true, .script_active = true}});

    // --- SCENA03: Wyndia & Mt. Boumore ---
    add({.chapter = 3,
         .area = 37,
         .phase = P::Step,
         .x = R::half_open(32.0f, 36.0f),
         .y = R::exact(65.5f),
         .forbidden_flags = flag_bit(21),
         .effect = {.scene = 4, .sub_step = 5, .message_id = 51, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 41,
         .phase = P::Step,
         .x = R::exact(92.0f),
         .y = R::half_open(7.0f, 9.0f),
         .forbidden_flags = flag_bit(7),
         .effect = {.scene = 3, .sub_step = 10, .set_flag = 7, .blocks_step = true}});
    add({.chapter = 3,
         .area = 50,
         .phase = P::Step,
         .x = R::half_open(21.0f, 22.0f),
         .y = R::half_open(52.0f, 54.0f),
         .required_flags = flag_bit(26),
         .effect = {.scene = 5, .sub_step = 16, .message_id = 31, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 51,
         .phase = P::Step,
         .x = R::half_open(2.0f, 5.0f),
         .y = R::exact(6.0f),
         .forbidden_flags = flag_bit(1) | flag_bit(0),
         .effect = {.scene = 2}});
    add({.chapter = 3,
         .area = 51,
         .phase = P::Step,
         .x = R::half_open(3.0f, 5.0f),
         .y = R::exact(4.0f),
         .required_flags = flag_bit(0),
         .forbidden_flags = flag_bit(1),
         .effect = {.scene = 1}});
    add({.chapter = 3,
         .area = 69,
         .phase = P::Step,
         .x = R::exact(58.5f),
         .y = R::half_open(60.0f, 62.0f),
         .forbidden_flags = flag_bit(24),
         .effect = {.scene = 5, .message_id = 18, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 69,
         .phase = P::Step,
         .x = R::half_open(31.0f, 33.0f),
         .y = R::exact(2.5f),
         .forbidden_flags = flag_bit(24),
         .effect = {.scene = 5, .message_id = 18, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 69,
         .phase = P::Step,
         .x = R::half_open(31.0f, 33.0f),
         .y = R::exact(76.5f),
         .forbidden_flags = flag_bit(24),
         .effect = {.scene = 5, .message_id = 18, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 99,
         .phase = P::Step,
         .x = R::exact(10.5f),
         .y = R::half_open(36.0f, 38.0f),
         .forbidden_flags = flag_bit(27),
         .required_room = 2,
         .effect = {.scene = 6, .sub_step = 5, .message_id = 12, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 99,
         .phase = P::Step,
         .x = R::half_open(5.0f, 7.0f),
         .y = R::exact(11.5f),
         .required_flags = flag_bit(27),
         .forbidden_flags = flag_bit(28),
         .required_room = 3,
         .effect = {.scene = 6, .sub_step = 15, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 99,
         .phase = P::Step,
         .x = R::half_open(5.0f, 7.0f),
         .y = R::exact(11.5f),
         .required_flags = flag_bit(27) | flag_bit(28),
         .required_room = 3,
         .effect = {.scene = 6, .sub_step = 13, .message_id = 17, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 71,
         .phase = P::Arrive,
         .x = R::half_open(14.0f, 18.0f),
         .y = R::exact(73.0f),
         .forbidden_flags = flag_bit(30),
         .effect = {.scene = 8, .sub_step = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 3,
         .area = 99,
         .phase = P::CellInteract,
         .x = R::cell(35),
         .y = R::cell(79),
         .facing_mask = facing_bit(1),
         .effect = {.scene = 7, .message_id = 25, .blocks_step = true, .script_active = true}});

    // --- SCENA04: Momo's Tower ---
    add({.chapter = 4,
         .area = 40,
         .phase = P::Step,
         .x = R::half_open(87.0f, 91.0f),
         .y = R::half_open(19.0f, 22.0f),
         .forbidden_flags = flag_bit(2),
         .facing_mask = kFacingNotDown,
         .effect = {.scene = 1, .sub_step = 1, .set_flag = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 4,
         .area = 40,
         .phase = P::Step,
         .x = R::half_open(87.0f, 91.0f),
         .y = R::half_open(11.0f, 17.0f),
         .required_flags = flag_bit(2),
         .forbidden_flags = flag_bit(3),
         .facing_mask = kFacingNotDown,
         .effect = {.scene = 1, .message_id = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 4,
         .area = 40,
         .phase = P::Step,
         .x = R::exact(77.5f),
         .y = R::half_open(24.0f, 26.0f),
         .required_flags = flag_bit(2),
         .forbidden_flags = flag_bit(3),
         .effect = {.scene = 1, .message_id = 3, .blocks_step = true, .script_active = true}});
    add({.chapter = 4,
         .area = 40,
         .phase = P::Step,
         .x = R::half_open(31.0f, 34.0f),
         .y = R::exact(36.5f),
         .required_flags = flag_bit(2) | flag_bit(3),
         .forbidden_flags = flag_bit(7),
         .effect = {.scene = 1, .message_id = 38, .blocks_step = true, .script_active = true}});
    add({.chapter = 4,
         .area = 48,
         .phase = P::CellInteract,
         .x = R::cell_range(0x83u, 0x84u),
         .y = R::cell(6),
         .facing_mask = facing_bit(5),
         .effect = {.scene = 2, .blocks_step = true, .script_active = true}});

    // --- SCENA05: Dump & Contest of Champions ---
    add({.chapter = 5,
         .area = 49,
         .phase = P::Step,
         .x = R::exact_or(77.0f, 77.5f),
         .y = R::closed(33.0f, 37.5f),
         .required_flags = flag_bit(9),
         .forbidden_flags = flag_bit(11),
         .effect = {.scene = 7, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 52,
         .phase = P::Step,
         .x = R::closed(147.0f, 148.5f),
         .y = R::exact_or(6.0f, 6.5f),
         .forbidden_flags = flag_bit(5),
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 52,
         .phase = P::Step,
         .x = R::closed(132.0f, 134.5f),
         .y = R::exact_or(12.0f, 12.5f),
         .required_flags = flag_bit(5),
         .forbidden_flags = flag_bit(9),
         .effect = {.scene = 4, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 52,
         .phase = P::Step,
         .x = R::closed(132.0f, 134.5f),
         .y = R::exact_or(24.0f, 24.5f),
         .required_flags = flag_bit(5),
         .forbidden_flags = flag_bit(9),
         .effect = {.scene = 4, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 67,
         .phase = P::Step,
         .x = R::closed(29.0f, 30.5f),
         .y = R::exact_or(52.0f, 52.5f),
         .effect = {.scene = 11, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 68,
         .phase = P::Step,
         .x = R::closed(25.0f, 31.5f),
         .y = R::exact_or(36.0f, 36.5f),
         .forbidden_flags = flag_bit(0),
         .effect = {.scene = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 78,
         .phase = P::Step,
         .x = R::exact_or(40.5f, 41.0f),
         .y = R::closed(126.0f, 129.5f),
         .required_flags = flag_bit(61),
         .forbidden_flags = flag_bit(50),
         .effect = {.scene = 19, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 78,
         .phase = P::Step,
         .x = R::exact_or(31.0f, 31.5f),
         .y = R::closed(113.0f, 114.5f),
         .required_flags = flag_bit(61),
         .forbidden_flags = flag_bit(50),
         .effect = {.scene = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 78,
         .phase = P::Step,
         .x = R::exact_or(31.0f, 31.5f),
         .y = R::closed(113.0f, 114.5f),
         .required_flags = flag_bit(61) | flag_bit(50),
         .effect = {.scene = 22, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 52,
         .phase = P::CellInteract,
         .x = R::cell_range(0x84u, 0x85u),
         .y = R::cell(0x10u),
         .required_flags = flag_bit(6),
         .forbidden_flags = flag_bit(9),
         .facing_mask = facing_bit(7),
         .effect = {.sub_step = 1, .event_flag = 0x26, .blocks_step = true, .script_active = true}});
    add({.chapter = 5,
         .area = 52,
         .phase = P::CellInteract,
         .x = R::cell_range(0x84u, 0x85u),
         .y = R::cell(0x13u),
         .required_flags = flag_bit(6),
         .forbidden_flags = flag_bit(9),
         .facing_mask = facing_bit(7),
         .effect = {.sub_step = 0x19, .event_flag = 0x25, .blocks_step = true, .script_active = true}});

    // --- SCENA06: Rhapala & Lighthouse ---
    add({.chapter = 6,
         .area = 39,
         .phase = P::Step,
         .x = R::exact_or(49.0f, 49.5f),
         .y = R::closed(39.0f, 41.5f),
         .effect = {.scene = 2, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 39,
         .phase = P::Step,
         .x = R::closed(67.0f, 68.5f),
         .y = R::exact_or(55.0f, 55.5f),
         .required_flags = flag_bit(7),
         .forbidden_flags = flag_bit(8),
         .effect = {.scene = 3, .set_flag = 8, .script_active = true}});
    add({.chapter = 6,
         .area = 57,
         .phase = P::Step,
         .x = R::closed(39.0f, 50.5f),
         .y = R::exact_or(82.0f, 82.5f),
         .required_flags = flag_bit(16),
         .forbidden_flags = flag_bit(17),
         .effect = {.scene = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 67,
         .phase = P::Step,
         .x = R::closed(28.0f, 31.5f),
         .y = R::exact_or(31.0f, 31.5f),
         .forbidden_flags = flag_bit(0),
         .effect = {.scene = 12, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::Step,
         .x = R::exact_or(48.0f, 49.5f),
         .y = R::closed(4.0f, 9.5f),
         .required_flags = flag_bit(39),
         .forbidden_flags = flag_bit(40),
         .effect = {.scene = 14, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::Step,
         .x = R::exact_or(27.5f, 28.0f),
         .y = R::closed(4.0f, 9.5f),
         .required_flags = flag_bit(39),
         .forbidden_flags = flag_bit(42),
         .effect = {.scene = 14, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 94,
         .phase = P::Step,
         .x = R::exact_or(67.0f, 67.5f),
         .y = R::closed(50.0f, 52.5f),
         .required_flags = flag_bit(13),
         .forbidden_flags = flag_bit(14),
         .effect = {.scene = 4, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 94,
         .phase = P::Step,
         .x = R::exact_or(27.5f, 28.0f),
         .y = R::closed(61.0f, 63.5f),
         .forbidden_flags = flag_bit(30),
         .effect = {.scene = 4, .sub_step = 30, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 94,
         .phase = P::Step,
         .x = R::exact_or(27.5f, 28.0f),
         .y = R::closed(61.0f, 63.5f),
         .required_flags = flag_bit(30),
         .forbidden_flags = flag_bit(36),
         .effect = {.scene = 10, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x5du, 0x5eu),
         .y = R::cell(0x34u),
         .facing_mask = facing_bit(1),
         .extra = E::RequireFlameChrysm,
         .effect = {.scene = 0x0b, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x5du, 0x5eu),
         .y = R::cell(0x34u),
         .facing_mask = facing_bit(1),
         .extra = E::RequireNoFlameChrysm,
         .effect = {.scene = 0x0b, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x5du, 0x5eu),
         .y = R::cell(0x2eu),
         .forbidden_flags = flag_bit(39),
         .facing_mask = facing_bit(1),
         .effect = {.scene = 0x0d, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x5du, 0x5eu),
         .y = R::cell(0x2eu),
         .required_flags = flag_bit(39),
         .facing_mask = facing_bit(1),
         .effect = {.blocks_step = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x74u, 0x75u),
         .y = R::cell(0x06u),
         .forbidden_flags = flag_bit(0x27),
         .facing_mask = facing_bit(1),
         .effect = {.scene = 15, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x74u, 0x75u),
         .y = R::cell(0x06u),
         .required_flags = flag_bit(0x27),
         .facing_mask = facing_bit(1),
         .extra = E::RequireNotEventFlags5And6,
         .effect = {.scene = 15, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x74u, 0x75u),
         .y = R::cell(0x06u),
         .required_flags = flag_bit(0x27),
         .forbidden_flags = flag_bit(0x2c),
         .facing_mask = facing_bit(1),
         .extra = E::RequireEventFlags5And6,
         .effect = {.scene = 15, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 6,
         .area = 77,
         .phase = P::CellInteract,
         .x = R::cell_range(0x74u, 0x75u),
         .y = R::cell(0x06u),
         .required_flags = flag_bit(0x27) | flag_bit(0x2c),
         .facing_mask = facing_bit(1),
         .extra = E::RequireEventFlags5And6,
         .effect = {.scene = 15, .sub_step = 30, .blocks_step = true, .script_active = true}});

    // --- SCENA07: Angel Tower ---
    add({.chapter = 7,
         .area = 74,
         .phase = P::Step,
         .x = R::exact(52.5f),
         .y = R::half_open(19.0f, 23.0f),
         .required_flags = flag_bit(4),
         .forbidden_flags = flag_bit(7),
         .effect = {.scene = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .forbidden_flags = flag_bit(4),
         .facing_mask = kFacingNotDown,
         .effect = {.blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .required_flags = flag_bit(4),
         .facing_mask = kFacingNotDown,
         .extra = E::RequireNoGarr,
         .effect = {.blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 85,
         .phase = P::Step,
         .x = R::half_open(37.0f, 39.0f),
         .y = R::exact(28.5f),
         .forbidden_flags = flag_bit(9),
         .effect = {.scene = 6, .sub_step = 5, .message_id = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 105,
         .phase = P::Step,
         .y = R::at_least(30.0f),
         .facing_mask = kFacingGe3,
         .effect = {.scene = 8, .message_id = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 175,
         .phase = P::Step,
         .x = R::half_open(24.0f, 46.0f),
         .y = R::half_open(32.0f, 37.0f),
         .required_flags = flag_bit(0),
         .forbidden_flags = flag_bit(1),
         .effect = {.scene = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 7,
         .area = 103,
         .phase = P::Arrive,
         .x = R::half_open(74.0f, 76.0f),
         .y = R::at_most(32.0f),
         .forbidden_flags = flag_bit(3),
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});

    // --- SCENA08: Adult Timeskip ---
    add({.chapter = 8,
         .area = 1,
         .phase = P::Step,
         .x = R::exact(51.5f),
         .y = R::half_open(39.0f, 41.0f),
         .forbidden_flags = flag_bit(6),
         .effect = {.scene = 4, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 1,
         .phase = P::Step,
         .x = R::exact(51.5f),
         .y = R::half_open(39.0f, 41.0f),
         .required_flags = flag_bit(6),
         .forbidden_flags = flag_bit(7),
         .effect = {.scene = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 70,
         .phase = P::Step,
         .x = R::exact(56.5f),
         .y = R::half_open(46.0f, 50.0f),
         .effect = {.set_flag = 22}});
    add({.chapter = 8,
         .area = 1,
         .phase = P::Arrive,
         .x = R::half_open(28.0f, 30.0f),
         .y = R::half_open(43.0f, 45.0f),
         .forbidden_flags = flag_bit(5),
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 12,
         .phase = P::Arrive,
         .x = R::exact(47.0f),
         .y = R::at_most(31.0f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0d),
         .extra = E::RequireCurrentStepNot8,
         .effect = {.scene = 8, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 12,
         .phase = P::Arrive,
         .x = R::exact(27.0f),
         .y = R::exact(17.0f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0d) | flag_bit(0x18),
         .effect = {.set_flag = 0x18}});
    add({.chapter = 8,
         .area = 12,
         .phase = P::Arrive,
         .x = R::exact(22.0f),
         .y = R::exact(13.0f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0d) | flag_bit(0x19),
         .effect = {.set_flag = 0x19}});
    add({.chapter = 8,
         .area = 12,
         .phase = P::Arrive,
         .x = R::exact(17.0f),
         .y = R::exact(19.0f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0d) | flag_bit(0x1a),
         .effect = {.set_flag = 0x1a}});
    add({.chapter = 8,
         .area = 12,
         .phase = P::Arrive,
         .x = R::exact(7.0f),
         .y = R::exact(19.0f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0d),
         .effect = {.scene = 8, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 13,
         .phase = P::Arrive,
         .x = R::half_open(28.0f, 30.0f),
         .y = R::at_most(3.5f),
         .required_flags = flag_bit(0x0f),
         .forbidden_flags = flag_bit(0x10),
         .effect = {.scene = 9, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 35,
         .phase = P::Arrive,
         .x = R::half_open(69.0f, 72.0f),
         .y = R::half_open(55.0f, 58.0f),
         .forbidden_flags = flag_bit(8),
         .facing_mask = kFacingNotLeft,
         .effect = {.scene = 6, .blocks_step = true, .script_active = true}});
    add({.chapter = 8,
         .area = 43,
         .phase = P::Arrive,
         .x = R::half_open(32.0f, 38.0f),
         .y = R::at_least(15.0f),
         .required_flags = flag_bit(0x14),
         .forbidden_flags = flag_bit(0x15),
         .effect = {.scene = 0x0b, .blocks_step = true, .script_active = true}});

    // --- SCENA09: Hidden Factory & Angel Tower Return ---
    add({.chapter = 9,
         .area = 37,
         .phase = P::Step,
         .x = R::closed(32.0f, 35.5f),
         .y = R::closed(65.0f, 65.5f),
         .required_flags = flag_bit(0x2e),
         .forbidden_flags = flag_bit(0x38),
         .effect = {.scene = 0x0f, .sub_step = 0x0f, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 39,
         .phase = P::Step,
         .x = R::exact_or(49.0f, 49.5f),
         .y = R::closed(39.0f, 41.5f),
         .effect = {.scene = 0x0f, .sub_step = 0x1e, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 41,
         .phase = P::Step,
         .x = R::at_most(64.5f),
         .y = R::closed(39.0f, 40.5f),
         .required_flags = flag_bit(0x38),
         .forbidden_flags = flag_bit(0x23),
         .effect = {.scene = 0x0f, .sub_step = 0x64, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 41,
         .phase = P::Step,
         .x = R::closed(72.0f, 75.5f),
         .y = R::exact_or(37.0f, 37.5f),
         .required_flags = flag_bit(0x38),
         .forbidden_flags = flag_bit(0x23),
         .effect = {.scene = 0x0f, .sub_step = 0x64, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 41,
         .phase = P::Step,
         .x = R::exact_or(4.0f, 3.5f),
         .y = R::closed(2.0f, 3.5f),
         .required_flags = flag_bit(0x38),
         .forbidden_flags = flag_bit(0x23),
         .effect = {.scene = 0x0f, .sub_step = 0x64, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 46,
         .phase = P::Step,
         .x = R::closed(15.0f, 16.5f),
         .y = R::exact_or(34.0f, 34.5f),
         .required_flags = flag_bit(0x23),
         .forbidden_flags = flag_bit(0x24),
         .effect = {.scene = 0x10, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 49,
         .phase = P::Step,
         .x = R::closed(38.5f, 43.5f),
         .y = R::closed(43.0f, 47.5f),
         .forbidden_flags = flag_bit(2),
         .effect = {.scene = 2, .set_flag = 0x25, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 49,
         .phase = P::Step,
         .x = R::closed(41.0f, 43.5f),
         .y = R::closed(92.0f, 92.5f),
         .required_flags = flag_bit(2),
         .forbidden_flags = flag_bit(4),
         .effect = {.scene = 2, .sub_step = 0x0a, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 49,
         .phase = P::Step,
         .x = R::closed(78.0f, 78.5f),
         .y = R::closed(34.0f, 37.5f),
         .required_flags = flag_bit(0x1e),
         .forbidden_flags = flag_bit(0x2e),
         .effect = {.scene = 0x0e, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 59,
         .phase = P::Step,
         .x = R::closed(71.0f, 73.5f),
         .y = R::closed(9.0f, 10.5f),
         .required_flags = flag_bit(0x3a),
         .forbidden_flags = flag_bit(0x22),
         .effect = {.scene = 0x0f, .sub_step = 0x82, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 59,
         .phase = P::Step,
         .x = R::closed(41.0f, 41.5f),
         .y = R::closed(17.0f, 24.5f),
         .required_flags = flag_bit(0x3a) | flag_bit(0x22),
         .forbidden_flags = flag_bit(0x23),
         .effect = {.scene = 0x0f, .sub_step = 0x8c, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 119,
         .phase = P::Step,
         .x = R::closed(66.0f, 68.5f),
         .y = R::closed(60.0f, 62.5f),
         .required_flags = flag_bit(0x3d),
         .forbidden_flags = flag_bit(0x15),
         .effect = {.scene = 8, .sub_step = 0x14, .set_flag = 0x15, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 119,
         .phase = P::Step,
         .x = R::closed(66.0f, 68.5f),
         .y = R::closed(65.0f, 67.5f),
         .required_flags = flag_bit(0x3d),
         .forbidden_flags = flag_bit(0x16),
         .effect = {.scene = 8, .sub_step = 0x19, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 119,
         .phase = P::Step,
         .x = R::closed(10.0f, 10.5f),
         .y = R::closed(2.0f, 3.0f),
         .forbidden_flags = flag_bit(0x1e),
         .effect = {.scene = 9, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 119,
         .phase = P::Step,
         .x = R::closed(6.0f, 6.5f),
         .y = R::closed(2.0f, 3.0f),
         .required_flags = flag_bit(0x1e),
         .forbidden_flags = flag_bit(0x2c),
         .effect = {.scene = 9, .sub_step = 0x1e, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(64.0f, 69.0f),
         .required_flags = flag_bit(0x20),
         .forbidden_flags = flag_bit(0x21),
         .required_room = 0,
         .effect = {.scene = 0x0b, .sub_step = 0x1e, .set_flag = 0x21, .blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .forbidden_flags = flag_bit(0x20),
         .required_room = 0,
         .forbidden_leader = 2,
         .facing_mask = kFacingNotDown,
         .effect = {.blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .required_flags = flag_bit(0x21),
         .required_room = 0,
         .forbidden_leader = 2,
         .facing_mask = kFacingNotDown,
         .effect = {.blocks_step = true, .script_active = true}});
    add({.chapter = 9,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .forbidden_flags = flag_bit(0x20),
         .required_room = 0,
         .required_leader = 2,
         .facing_mask = kFacingNotDown,
         .effect = {.scene = 0x0b, .blocks_step = true, .script_active = true}});

    // --- SCENA10: Sea / Gaist / Guild Dock ---
    add({.chapter = 10,
         .area = 75,
         .phase = P::Step,
         .x = R::at_most(4.0f),
         .y = R::half_open(107.0f, 111.0f),
         .forbidden_flags = flag_bit(0x10),
         .required_room = 1,
         .effect = {.scene = 4, .sub_step = 0x1e, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .required_room = 0,
         .facing_mask = kFacingNotDown,
         .extra = E::RequireNoGarr,
         .effect = {.script_var0 = 0x10, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 82,
         .phase = P::Step,
         .x = R::half_open(34.0f, 38.0f),
         .y = R::half_open(60.0f, 65.0f),
         .forbidden_flags = flag_bit(0x3d) | flag_bit(0x33),
         .required_room = 0,
         .facing_mask = kFacingNotDown,
         .extra = E::RequireGarr,
         .effect = {.scene = 0x0b, .sub_step = 0x23, .set_flag = 0x33, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 82,
         .phase = P::Step,
         .x = R::exact(69.5f),
         .y = R::half_open(35.0f, 37.0f),
         .required_flags = flag_bit(0x3d),
         .required_room = 0,
         .effect = {.set_flag = 7}});
    add({.chapter = 10,
         .area = 120,
         .phase = P::Step,
         .x = R::exact(5.5f),
         .y = R::half_open(17.0f, 21.0f),
         .forbidden_flags = flag_bit(0x37),
         .required_room = 0,
         .extra = E::RequireGarr,
         .effect = {.scene = 0x0d,
                    .warp_area = 120,
                    .warp_pos = {38.0f, 113.0f},
                    .set_flag = 0x37,
                    .blocks_step = true,
                    .script_active = true}});
    add({.chapter = 10,
         .area = 120,
         .phase = P::Step,
         .x = R::exact(43.5f),
         .y = R::half_open(116.0f, 118.0f),
         .required_flags = flag_bit(0x3b),
         .forbidden_flags = flag_bit(0x3c),
         .required_room = 5,
         .effect = {.scene = 0x0d, .sub_step = 0x0a, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 128,
         .phase = P::Step,
         .x = R::half_open(24.0f, 29.0f),
         .y = R::exact(17.5f),
         .required_flags = flag_bit(0x0b),
         .forbidden_flags = flag_bit(0x0e),
         .required_room = 0,
         .facing_mask = kFacingLe2,
         .effect = {.scene = 4, .sub_step = 0x14, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 128,
         .phase = P::Step,
         .x = R::exact(82.0f),
         .y = R::half_open(7.0f, 10.0f),
         .required_flags = flag_bit(0x0c),
         .required_room = 3,
         .effect = {.scene = 4, .clear_flag = 0x0c, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 58,
         .phase = P::Arrive,
         .x = R::half_open(28.0f, 33.0f),
         .y = R::at_least(48.0f),
         .required_flags = flag_bit(8),
         .forbidden_flags = flag_bit(9),
         .effect = {.set_flag = 9, .event_flag = 67, .script_var0 = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 105,
         .phase = P::Arrive,
         .y = R::at_least(29.0f),
         .forbidden_flags = flag_bit(53),
         .required_room = 0,
         .effect = {.scene = 12, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 120,
         .phase = P::Arrive,
         .x = R::exact(37.0f),
         .y = R::exact(116.5f),
         .required_flags = flag_bit(59),
         .forbidden_flags = flag_bit(60),
         .required_room = 5,
         .effect = {.scene = 13, .sub_step = 15, .script_active = true}});
    add({.chapter = 10,
         .area = 128,
         .phase = P::Arrive,
         .x = R::half_open(32.0f, 37.0f),
         .y = R::at_least(42.0f),
         .forbidden_flags = flag_bit(10),
         .effect = {.scene = 3, .blocks_step = true, .script_active = true}});
    add({.chapter = 10,
         .area = 128,
         .phase = P::Arrive,
         .x = R::half_open(31.0f, 33.0f),
         .y = R::at_most(55.0f),
         .required_flags = flag_bit(11),
         .forbidden_flags = flag_bit(13),
         .effect = {.scene = 4, .sub_step = 10, .blocks_step = true, .script_active = true}});

    // --- SCENA11: Mariner Voyage ---
    add({.chapter = 11,
         .area = 121,
         .phase = P::Arrive,
         .x = R::at_most(22.0f),
         .forbidden_flags = flag_bit(0),
         .facing_mask = kFacingSea,
         .effect = {.scene = 1, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 11,
         .area = 121,
         .phase = P::Arrive,
         .x = R::at_most(22.0f),
         .forbidden_flags = flag_bit(0),
         .facing_mask = kFacingNotSea,
         .effect = {.scene = 1, .sub_step = 0x32, .blocks_step = true, .script_active = true}});
    add({.chapter = 11,
         .area = 121,
         .phase = P::Arrive,
         .x = R::at_most(22.0f),
         .required_flags = flag_bit(0),
         .effect = {.scene = 1, .sub_step = 0x3c, .blocks_step = true, .script_active = true}});

    // --- SCENA12: Black Ship & Ammonite ---
    add({.chapter = 12,
         .area = 134,
         .phase = P::Step,
         .x = R::closed(31.5f, 32.5f),
         .y = R::closed(36.5f, 39.0f),
         .forbidden_flags = flag_bit(1),
         .effect = {.scene = 9, .sub_step = 0x0a, .set_flag = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 134,
         .phase = P::Step,
         .x = R::closed(46.0f, 47.5f),
         .y = R::closed(41.0f, 42.0f),
         .max_z = 512.0f,
         .required_flags = flag_bit(1),
         .effect = {.scene = 9, .sub_step = 0x21, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 133,
         .phase = P::Step,
         .x = R::closed(51.0f, 52.5f),
         .y = R::closed(41.0f, 41.5f),
         .forbidden_flags = flag_bit(0x19),
         .effect = {.scene = 4, .sub_step = 0x0a, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 136,
         .phase = P::Step,
         .x = R::greater_than(27.0f),
         .y = R::half_open(7.0f, 12.0f),
         .required_flags = flag_bit(0x25),
         .forbidden_flags = flag_bit(0x26),
         .effect = {.scene = 5, .sub_step = 0x1b, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 188,
         .phase = P::Step,
         .x = R::closed(28.0f, 29.5f),
         .y = R::closed(3.5f, 4.5f),
         .forbidden_flags = flag_bit(0x2b),
         .effect = {.scene = 7, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 188,
         .phase = P::Step,
         .x = R::closed(57.0f, 58.5f),
         .y = R::closed(71.0f, 72.5f),
         .forbidden_flags = flag_bit(0x2b),
         .effect = {.scene = 7, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 188,
         .phase = P::Step,
         .x = R::closed(54.5f, 55.0f),
         .y = R::closed(63.0f, 63.5f),
         .forbidden_flags = flag_bit(0x2b),
         .effect = {.scene = 7, .sub_step = 0x0a, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 121,
         .phase = P::Arrive,
         .x = R::at_most(22.0f),
         .required_flags = flag_bit(0),
         .effect = {.scene = 2, .sub_step = 0x3c, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 136,
         .phase = P::CellInteract,
         .x = R::cell(9),
         .y = R::cell_range(89, 91),
         .required_leader = 5,
         .effect = {.scene = 5, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 136,
         .phase = P::CellInteract,
         .x = R::cell(9),
         .y = R::cell_range(89, 91),
         .forbidden_leader = 5,
         .effect = {.scene = 5, .sub_step = 0, .blocks_step = true, .script_active = true}});
    add({.chapter = 12,
         .area = 188,
         .phase = P::CellInteract,
         .x = R::cell(15),
         .y = R::cell(59),
         .forbidden_flags = flag_bit(42),
         .effect = {.scene = 7, .blocks_step = true, .script_active = true}});

    // --- SCENA13: Kombinat / Dragnier / Elder ---
    add({.chapter = 13,
         .area = 86,
         .phase = P::Step,
         .x = R::exact(66.5f),
         .y = R::half_open(58.0f, 60.0f),
         .forbidden_flags = flag_bit(14),
         .required_room = 1,
         .effect = {.scene = 4, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 112,
         .phase = P::Step,
         .x = R::half_open(54.0f, 57.0f),
         .y = R::half_open(50.0f, 54.0f),
         .forbidden_flags = flag_bit(15),
         .required_room = 4,
         .facing_mask = kFacingNotLeft,
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 127,
         .phase = P::Step,
         .x = R::exact(3.5f),
         .y = R::half_open(6.0f, 9.0f),
         .required_room = 0,
         .effect = {.set_flag = 6}});
    add({.chapter = 13,
         .area = 143,
         .phase = P::Step,
         .x = R::exact(59.5f),
         .y = R::half_open(31.0f, 35.0f),
         .forbidden_flags = flag_bit(20),
         .required_room = 0,
         .effect = {.scene = 6, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 143,
         .phase = P::Step,
         .x = R::exact(59.5f),
         .y = R::half_open(31.0f, 35.0f),
         .required_flags = flag_bit(29),
         .forbidden_flags = flag_bit(30),
         .required_room = 0,
         .effect = {.scene = 8, .sub_step = 5, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 143,
         .phase = P::Step,
         .x = R::exact(66.5f),
         .y = R::half_open(100.0f, 103.0f),
         .forbidden_flags = flag_bit(17),
         .required_room = 1,
         .effect = {.scene = 6, .blocks_step = true, .script_active = true}});
    // AREA144 room 2 Dragnier door leader/flag setup dispatch.
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x18),
         .required_room = 2,
         .required_leader = 2,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 1, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x18),
         .required_room = 2,
         .forbidden_leader = 2,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = kNoSetupParty, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19),
         .required_room = 2,
         .required_leader = 8,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 4, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19),
         .required_room = 2,
         .required_leader = 5,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 3, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x19),
         .required_room = 2,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 2, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18) | flag_bit(0x19),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x1a),
         .required_room = 2,
         .forbidden_leader = 7,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 5, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18) | flag_bit(0x19),
         .forbidden_flags = flag_bit(0x1b) | flag_bit(0x1a),
         .required_room = 2,
         .required_leader = 7,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = kNoSetupParty, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18) | flag_bit(0x19) | flag_bit(0x1a),
         .forbidden_flags = flag_bit(0x1b),
         .required_room = 2,
         .required_leader = 7,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = 8, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 144,
         .phase = P::Step,
         .x = R::half_open(37.0f, 38.0f),
         .y = R::half_open(29.0f, 31.0f),
         .required_flags = flag_bit(0x18) | flag_bit(0x19) | flag_bit(0x1a),
         .forbidden_flags = flag_bit(0x1b),
         .required_room = 2,
         .forbidden_leader = 7,
         .facing_mask = kFacingSea,
         .effect = {.setup_party = kNoSetupParty, .script_var0 = 1, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 145,
         .phase = P::Step,
         .x = R::half_open(10.0f, 12.0f),
         .y = R::half_open(98.0f, 101.0f),
         .forbidden_flags = flag_bit(11),
         .facing_mask = kFacingSea,
         .extra = E::RequireColonyEvent45,
         .effect = {.scene = 3, .sub_step = 20, .setup_party = 9, .blocks_step = true}});
    add({.chapter = 13,
         .area = 151,
         .phase = P::Step,
         .x = R::exact(20.5f),
         .y = R::half_open(18.0f, 27.0f),
         .effect = {.scene = 8, .sub_step = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 155,
         .phase = P::Step,
         .x = R::exact(2.5f),
         .y = R::half_open(48.0f, 50.0f),
         .forbidden_flags = flag_bit(2),
         .required_room = 0,
         .effect = {.scene = 2, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 143,
         .phase = P::Arrive,
         .x = R::half_open(46.0f, 47.0f),
         .y = R::half_open(31.0f, 35.0f),
         .required_flags = flag_bit(0x1c),
         .forbidden_flags = flag_bit(0x1d),
         .required_room = 0,
         .effect = {.scene = 8, .blocks_step = true, .script_active = true}});
    add({.chapter = 13,
         .area = 145,
         .phase = P::Arrive,
         .x = R::half_open(64.0f, 66.0f),
         .y = R::half_open(106.0f, 107.0f),
         .forbidden_flags = flag_bit(0x0a),
         .required_room = 5,
         .effect = {.set_flag = 0x0a}});

    // --- SCENA14: Desert of Death / Caer Xhan / Eden / Teepo ---
    add({.chapter = 14,
         .area = 148,
         .phase = P::Step,
         .x = R::exact(115.5f),
         .y = R::half_open(54.0f, 56.0f),
         .forbidden_flags = flag_bit(0x10),
         .required_room = 4,
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 14,
         .area = 191,
         .phase = P::Step,
         .required_flags = flag_bit(5),
         .extra = E::RequireOasisSand,
         .effect = {.scene = 2, .sub_step = 20, .blocks_step = true, .script_active = true}});
    add({.chapter = 14,
         .area = 141,
         .phase = P::Arrive,
         .x = R::less_than(79.5f),
         .y = R::half_open(7.0f, 15.0f),
         .forbidden_flags = flag_bit(21),
         .required_room = 0,
         .effect = {.scene = 7, .sub_step = 0, .script_active = true}});
    add({.chapter = 14,
         .area = 141,
         .phase = P::Arrive,
         .x = R::less_than(73.5f),
         .y = R::half_open(9.0f, 13.0f),
         .required_flags = flag_bit(21),
         .forbidden_flags = flag_bit(22),
         .required_room = 0,
         .effect = {.scene = 7, .sub_step = 1, .script_active = true}});
    add({.chapter = 14,
         .area = 141,
         .phase = P::Arrive,
         .x = R::less_than(64.5f),
         .y = R::half_open(9.0f, 13.0f),
         .required_flags = flag_bit(21) | flag_bit(22),
         .forbidden_flags = flag_bit(23),
         .required_room = 0,
         .effect = {.scene = 7, .sub_step = 2, .script_active = true}});
    add({.chapter = 14,
         .area = 141,
         .phase = P::Arrive,
         .x = R::less_than(57.5f),
         .y = R::half_open(49.0f, 53.0f),
         .forbidden_flags = flag_bit(25),
         .required_room = 1,
         .extra = E::RequireDreamEvent7a,
         .effect = {.scene = 7, .sub_step = 3, .script_active = true}});
    add({.chapter = 14,
         .area = 141,
         .phase = P::Arrive,
         .x = R::less_than(45.5f),
         .y = R::half_open(49.0f, 53.0f),
         .required_flags = flag_bit(25),
         .forbidden_flags = flag_bit(26),
         .required_room = 1,
         .extra = E::RequireDreamEvent7a,
         .effect = {.scene = 7, .sub_step = 4, .script_active = true}});
    add({.chapter = 14,
         .area = 142,
         .phase = P::Arrive,
         .x = R::half_open(19.0f, 23.0f),
         .y = R::less_than(29.5f),
         .forbidden_flags = flag_bit(28),
         .required_room = 1,
         .effect = {.scene = 7, .sub_step = 5, .script_active = true}});
    add({.chapter = 14,
         .area = 142,
         .phase = P::Arrive,
         .x = R::less_than(44.5f),
         .y = R::half_open(38.0f, 42.0f),
         .forbidden_flags = flag_bit(31),
         .required_room = 3,
         .effect = {.scene = 7, .sub_step = 10, .script_active = true}});
    add({.chapter = 14,
         .area = 148,
         .phase = P::Arrive,
         .x = R::half_open(18.0f, 21.0f),
         .y = R::half_open(28.0f, 29.0f),
         .forbidden_flags = flag_bit(17),
         .required_room = 0,
         .effect = {.scene = 4, .sub_step = 10, .blocks_step = true, .script_active = true}});
    add({.chapter = 14,
         .area = 172,
         .phase = P::Arrive,
         .x = R::less_than(11.5f),
         .y = R::half_open(63.0f, 65.0f),
         .forbidden_flags = flag_bit(19),
         .required_room = 0,
         .effect = {.scene = 6, .sub_step = 10, .script_active = true}});
    add({.chapter = 14,
         .area = 191,
         .phase = P::Arrive,
         .x = R::half_open(29.0f, 34.0f),
         .y = R::half_open(20.0f, 22.0f),
         .required_flags = flag_bit(8),
         .forbidden_flags = flag_bit(9),
         .required_room = 0,
         .effect = {.scene = 2, .sub_step = 0x1d, .blocks_step = true, .script_active = true}});

    // --- SCENA15: Myria Station & Final Boss ---
    add({.chapter = 15,
         .area = 173,
         .phase = P::Step,
         .y = R::greater_than(71.0f),
         .forbidden_flags = flag_bit(1),
         .required_room = 1,
         .effect = {.scene = 3, .sub_step = 15, .script_active = true}});
    add({.chapter = 15,
         .area = 173,
         .phase = P::Step,
         .x = R::at_least(45.0f),
         .y = R::half_open(120.0f, 128.0f),
         .required_room = 2,
         .extra = E::RequireNoStationEvent81,
         .effect = {.scene = 3, .script_active = true}});
    add({.chapter = 15,
         .area = 174,
         .phase = P::Step,
         .x = R::exact(65.5f),
         .y = R::half_open(34.0f, 37.0f),
         .required_room = 0,
         .effect = {.scene = 4, .blocks_step = true, .script_active = true}});
    add({.chapter = 15,
         .area = 174,
         .phase = P::Arrive,
         .x = R::at_least(68.0f),
         .y = R::half_open(3.0f, 5.0f),
         .forbidden_flags = flag_bit(2),
         .effect = {.scene = 3, .sub_step = 0x14, .script_active = true}});
    add({.chapter = 15,
         .area = 174,
         .phase = P::Arrive,
         .x = R::at_most(83.0f),
         .y = R::half_open(46.0f, 49.0f),
         .required_flags = flag_bit(2),
         .forbidden_flags = flag_bit(4),
         .effect = {.scene = 3, .sub_step = 0x1e, .script_active = true}});
    add({.chapter = 15,
         .area = 174,
         .phase = P::Arrive,
         .x = R::half_open(35.0f, 39.0f),
         .y = R::at_most(58.0f),
         .required_flags = flag_bit(2) | flag_bit(4),
         .forbidden_flags = flag_bit(5),
         .effect = {.scene = 3, .sub_step = 0x28, .script_active = true}});
    constexpr u64 kAllMyriaFriends = flag_bit(12) | flag_bit(13) | flag_bit(14) | flag_bit(15) | flag_bit(16);
    add({.chapter = 15,
         .area = 174,
         .phase = P::Arrive,
         .x = R::exact(49.0f),
         .y = R::half_open(39.0f, 41.0f),
         .required_flags = flag_bit(2) | flag_bit(4) | flag_bit(5) | kAllMyriaFriends,
         .effect = {.scene = 5, .sub_step = 5, .script_active = true}});
    add({.chapter = 15,
         .area = 174,
         .phase = P::Arrive,
         .x = R::exact(49.0f),
         .y = R::half_open(39.0f, 41.0f),
         .required_flags = flag_bit(2) | flag_bit(4) | flag_bit(5),
         .effect = {.scene = 5, .sub_step = 0, .script_active = true}});

    // SCENA16..19 have no step/arrive triggers.
    return list;
}

} // namespace

bool FieldTrigger::matches(Vec2 pos, const TriggerContext& ctx) const noexcept {
    if ((ctx.flags & required_flags) != required_flags) return false;
    if ((ctx.flags & forbidden_flags) != 0u) return false;
    if (required_room >= 0 && std::cmp_not_equal(ctx.room, required_room)) return false;
    if (required_party_size >= 0 && std::cmp_not_equal(ctx.party_size, required_party_size)) return false;
    if (required_script_var1 >= 0 && (ctx.script_var1 & 0xffu) != static_cast<u32>(required_script_var1)) return false;
    if (required_leader >= 0 && std::cmp_not_equal(ctx.leader_id, required_leader)) return false;
    if (forbidden_leader >= 0 && std::cmp_equal(ctx.leader_id, forbidden_leader)) return false;
    if (facing_mask != kFacingAny && (facing_mask & facing_bit(ctx.facing)) == 0u) return false;
    if (!extra_matches(extra, ctx)) return false;
    if (std::isfinite(max_z)) {
        if (!std::isfinite(ctx.z) || ctx.z < 0.0f || ctx.z >= 32768.0f) return false;
        if (static_cast<f64>(ctx.z) >= static_cast<f64>(max_z) + kSubTileQuantum) return false;
    }
    return x.matches(pos.x) && y.matches(pos.y);
}

Opt<u32> parse_area_index(StrView area_id) noexcept {
    if (area_id.size() != 7u || !area_id.starts_with("area")) return {};
    u32 value = 0;
    for (usize i = 4; i < 7; ++i) {
        const char ch = area_id[i];
        if (ch < '0' || ch > '9') return {};
        value = value * 10u + static_cast<u32>(ch - '0');
    }
    return value;
}

u64 chapter_flag_mask(const FieldStory& story, u32 chapter) noexcept {
    u64 mask = 0;
    for (u32 bit = 0; bit < 64u; ++bit) {
        if (story.test(static_cast<u16>(0x0200u | bit), chapter, 0u)) mask |= u64{1} << bit;
    }
    return mask;
}

std::span<const FieldTrigger> all_chapter_triggers() noexcept {
    static const std::vector<FieldTrigger> kTriggers = build_chapter_triggers();
    return kTriggers;
}

void spawn_area_triggers(engine::sim::SimWorld& world, u32 chapter, u32 area_id) {
    auto& reg = world.registry();
    auto existing = reg.view<FieldTrigger>();
    reg.destroy(existing.begin(), existing.end());
    for (const FieldTrigger& trigger : all_chapter_triggers()) {
        if (trigger.chapter == chapter && trigger.area == area_id) {
            const entt::entity e = reg.create();
            reg.emplace<FieldTrigger>(e, trigger);
        }
    }
}

TriggerEffect evaluate_trigger_point(u32 chapter, u32 area_id, TriggerPhase phase, Vec2 pos,
                                     const TriggerContext& ctx) noexcept {
    for (const FieldTrigger& trigger : all_chapter_triggers()) {
        if (trigger.chapter != chapter || trigger.area != area_id || trigger.phase != phase) continue;
        if (trigger.matches(pos, ctx)) return trigger.effect;
    }
    return {};
}

namespace {

Opt<TriggerEffect> evaluate_spawned_phase(const engine::sim::SimWorld& world, TriggerPhase phase, Vec2 pos,
                                          const TriggerContext& ctx) noexcept {
    const FieldTrigger* best = nullptr;
    auto view = world.registry().view<const FieldTrigger>();
    for (const entt::entity e : view) {
        const auto& trigger = view.get<const FieldTrigger>(e);
        if (trigger.phase != phase) continue;
        if (best && trigger.priority >= best->priority) continue;
        if (trigger.matches(pos, ctx)) best = &trigger;
    }
    if (!best) return {};
    return best->effect;
}

} // namespace

Opt<TriggerHit> probe_field_triggers(const engine::sim::SimWorld& world, Vec2 from, Vec2 to,
                                     const TriggerContext& ctx) noexcept {
    if (world.registry().view<const FieldTrigger>().empty()) return {};

    struct Sample {
        f32 t;
        Vec2 point;
    };
    std::array<Sample, 16> samples{};
    usize count = 0;
    const auto push_sample = [&](f32 t, Vec2 pt) {
        if (count < samples.size()) samples[count++] = {t, pt};
    };
    const auto add_axis = [&](f32 a, f32 b, bool horizontal) {
        const f32 delta = b - a;
        if (std::abs(delta) < 1e-6f) return;
        const i32 lo = static_cast<i32>(std::ceil(std::min(a, b) * 2.0f));
        const i32 hi = static_cast<i32>(std::floor(std::max(a, b) * 2.0f));
        for (i32 half = lo; half <= hi; ++half) {
            const f32 coord = static_cast<f32>(half) * 0.5f;
            const f32 t = (coord - a) / delta;
            if (t <= 0.0f || t > 1.0f) continue;
            const Vec2 point =
                horizontal ? Vec2{coord, std::lerp(from.y, to.y, t)} : Vec2{std::lerp(from.x, to.x, t), coord};
            push_sample(t, point);
        }
    };
    add_axis(from.x, to.x, true);
    add_axis(from.y, to.y, false);
    push_sample(1.0f, to);
    std::stable_sort(samples.begin(), samples.begin() + static_cast<isize>(count),
                     [](const Sample& a, const Sample& b) { return a.t < b.t; });

    for (usize i = 0; i < count; ++i) {
        const Vec2 pt = samples[i].point;
        if (const auto step_hit = evaluate_spawned_phase(world, TriggerPhase::Step, pt, ctx)) {
            if (step_hit->active()) return TriggerHit{*step_hit, pt};
        }
        if (const auto arrive_hit = evaluate_spawned_phase(world, TriggerPhase::Arrive, pt, ctx)) {
            if (arrive_hit->active()) return TriggerHit{*arrive_hit, pt};
        }
    }
    return {};
}

Opt<TriggerEffect> probe_cell_triggers(const engine::sim::SimWorld& world, u32 cell_x, u32 cell_y,
                                       const TriggerContext& ctx) noexcept {
    const Vec2 pos{static_cast<f32>(cell_x), static_cast<f32>(cell_y)};
    return evaluate_spawned_phase(world, TriggerPhase::CellInteract, pos, ctx);
}

} // namespace bof3
