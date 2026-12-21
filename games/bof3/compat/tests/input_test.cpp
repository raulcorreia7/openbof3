#include <bof3/compat/input.hpp>
#include <bof3/config_menu.hpp>
#include <bof3/continue_menu.hpp>
#include <bof3/diary_menu.hpp>
#include <bof3/field_controls.hpp>
#include <bof3/menu_exit.hpp>
#include <bof3/menu_labels.hpp>
#include <bof3/name_editor.hpp>
#include <bof3/title_choice.hpp>
#include <bof3/title_sequence.hpp>
#include <bof3/types.hpp>

#include "sys/input.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <span>
#include <string_view>

#ifdef COMPAT_NATIVE_INPUT
  #include "battle_members_fixture.hpp"
  #include "config_probe.h"
  #include "menu_exit_oracle.h"
  #include "motion_fixture.hpp"
  #include "name_editor_oracle.h"
  #include "session_actor.h"
  #include "session_diary.h"
  #include "session_field.h"
  #include "session_formation.h"
  #include "session_labels.h"
  #include "session_menu.h"
  #include "title_choice_probe.h"

static bof3::MenuLabels& label_fixture() {
    static thread_local bof3::MenuLabels fixture;
    return fixture;
}

const bof3::MenuLabels& session_labels() {
    return label_fixture();
}

extern "C" bof3::i32 compat_override_label(const char* key, const char* text) {
    auto& labels = label_fixture();
    if (text) return labels.replace(key, text);
    labels.reset(key);
    return labels.get(key) == bof3::MenuLabels{}.get(key);
}

static bof3::transition::BattleMembersFixture& battle_fixture() {
    static thread_local bof3::transition::BattleMembersFixture fixture;
    return fixture;
}

bof3::BattleMembers session_battle_members() {
    return battle_fixture().bind();
}

bof3::PartyGather& session_party_gather() {
    return battle_fixture().gather;
}

bof3::WalkingParty session_walkers() {
    static thread_local bof3::transition::WalkingFixture fixture;
    return fixture.bind();
}

// External edits to a walking entity must survive the next unmodified import,
// while encounters, leader switches, role changes and scripts supersede stale edits.
static bool check_walk_ownership() {
    const auto party = session_walkers();
    const auto task = party.task(0);
    FieldPhase current{1, 0, 3, 65536, -32768, 0x00401234};
    current = session_field_resume(0, 7, 0, current);
    if (current.facing != 3 || current.x != 65536 || current.y != -32768 || current.z != 0x00401234 ||
        task.current.x != 1.0 || task.current.y != -0.5 || task.current.facing != 3)
        return false;
    // Unmodified provider preserves EnTT edits to task phase and live pose.
    task.current.step = 2;
    task.current.facing = 6;
    task.current.x = 12.25;
    task.current.y = -4.5;
    task.current.height = 3.0;
    current = session_field_resume(0, 7, 0, current);
    if (current.step != 2 || current.facing != 6 || current.x != 12 * 65536 + 16384 ||
        current.y != -4 * 65536 - 32768 || current.z != 3 * 65536)
        return false;
    // Leader switch changing the character in slot 0 supersedes stale local edits.
    task.current.mode = 4;
    task.current.x = 99.0;
    const auto swapped = session_field_resume(0, 8, 0, current);
    if (swapped.mode != 1 || swapped.x != current.x || task.current.x != 12.25) return false;
    // Role change between leader and follower supersedes local edits.
    task.current.step = 1;
    task.current.facing = 2;
    if (session_field_resume(0, 8, 1, current).step != 2 || task.current.facing != 6) return false;
    // Invalid byte selectors and non-finite pose edits are rejected safely.
    task.current.step = 1000;
    if (session_field_resume(0, 8, 1, current).step != 2 || task.current.step != 2) return false;
    task.current.facing = 300;
    if (session_field_resume(0, 8, 1, current).facing != 6 || task.current.facing != 6) return false;
    task.current.x = std::numeric_limits<bof3::f64>::quiet_NaN();
    if (session_field_resume(0, 8, 1, current).x != current.x || task.current.x != 12.25) return false;
    // Encounter or scene script takeover supersedes local edits.
    task.current.mode = 4;
    task.current.y = 50.0;
    const auto encounter = session_field_resume(0, 8, 1, {5, 0, 1, 2 * 65536, 4 * 65536, 0});
    if (encounter.mode != 5 || encounter.x != 2 * 65536 || task.current.y != 4.0) return false;
    FieldMotionFrame pose{0, 0, 3, 65536, 0, -1, 4, 0};
    (void)session_field_motion(0, 7, 1, 0, &pose);
    auto& member = task.route;
    if (!member.active || task.current.x != 1 || member.remaining != 4) return false;
    member.dx = 0.5;
    task.current.facing = 6;
    member.remaining = 1000;
    (void)session_field_motion(0, 7, 0, 0, &pose);
    if (pose.x != 98304 || pose.z != 3 - 131072 || pose.facing != 6 || pose.remaining != 255 || member.remaining != 999)
        return false;

    // A script moved this actor before the next timer callback.
    pose.x = -16384;
    pose.remaining = 2;
    (void)session_field_motion(0, 7, 0, 0, &pose);
    if (pose.x != 49152 || pose.remaining != 1 || member.dx != 1) return false;
    member.dx = -0.5;
    (void)session_field_motion(0, 8, 0, 0, &pose);
    if (task.current.character != 8 || pose.x != 114688 || pose.remaining) return false;
    const auto arrival = session_field_motion(0, 8, 0, 0, &pose);
    if (!arrival.end || member.active || pose.x != 114688) return false;

    // Replay the real pre-dispatch, timer and post-dispatch sequence on both roles.
    for (bof3::u32 slot : {0u, 1u}) {
        const auto walker = party.task(slot);
        const bof3::i32 follower = slot != 0;
        FieldPhase phase = session_field_resume(slot, 3, follower, {1, 1, 2, 0, 0, 0});
        FieldMotionFrame frame{0, 0, 0, 65536, 0, 0, 4, phase.facing};
        (void)session_field_motion(slot, 3, 1, 0, &frame);
        phase = session_field_resume(slot, 3, follower, {1, 2, frame.facing, frame.x, frame.y, frame.z});
        if (!walker.route.active || walker.current.x != 1) return false;
        walker.current.x = 6.5;
        walker.current.facing = 5;
        walker.route.dx = 1.5;
        walker.route.remaining = 12;
        phase = session_field_resume(slot, 3, follower, phase);
        frame.x = phase.x;
        frame.facing = phase.facing;
        (void)session_field_motion(slot, 3, 0, 0, &frame);
        phase = session_field_resume(slot, 3, follower, {1, 2, frame.facing, frame.x, frame.y, frame.z});
        if (phase.x != 8 * 65536 || phase.facing != 5 || frame.remaining != 11 || walker.current.x != 8 ||
            walker.route.dx != 1.5 || walker.route.remaining != 11)
            return false;
        // A native takeover must cancel an in-flight edit even with identical timer and velocity.
        walker.route.remaining = 25;
        phase.mode = 5;
        (void)session_field_resume(slot, 3, follower, phase);
        if (walker.route.active || walker.route.remaining || walker.route.dx) return false;
    }
    return true;
}

bof3::EncounterPacing::Progress& session_pace() {
    static thread_local bof3::EncounterPacing::Progress fixture;
    return fixture;
}

static bof3::FieldControls& field_fixture() {
    static thread_local bof3::FieldControls policy{};
    return policy;
}

const bof3::FieldControls& session_field_controls() {
    return field_fixture();
}

extern "C" bof3::i32 compat_schedule_resume(bof3::i32 skip);

static bool check_schedule_policy() {
    auto& schedule = field_fixture().schedule;
    const auto original = schedule;
    schedule.blocked = [](bof3::ActorSchedule::Gate gate, bool busy) noexcept {
        return gate != bof3::ActorSchedule::Gate::Message && busy;
    };
    schedule.delay = [](bof3::u32 ticks) noexcept { return ticks / 2; };
    const bool skip = compat_schedule_resume(1) != 0;
    schedule = original;
    return skip && compat_schedule_resume(0);
}

const bof3::DiaryMenu& session_diary() {
    static constexpr bof3::DiaryMenu policy{};
    return policy;
}

const bof3::ContinueMenu& session_continue() {
    static constexpr bof3::ContinueMenu policy{};
    return policy;
}

extern "C" {
bof3::i32 compat_check_labels(void);
bof3::i32 compat_check_diary(void);
bof3::i32 compat_check_load_menu(void);
bof3::i32 compat_check_save_record(void);
bof3::i32 compat_check_field(void);
bof3::i32 compat_check_forage(void);
bof3::i32 compat_check_actor(void);
bof3::i32 compat_check_pace(void);
bof3::i32 compat_check_encounters(void);
bof3::i32 compat_check_lineup(void);
bof3::i32 compat_check_formation(void);
bof3::i32 compat_check_walk_arrival(void);
bof3::i32 compat_check_cell_walk(void);
bof3::i32 compat_check_ladder(void);
bof3::i32 compat_check_transit(void);
bof3::i32 compat_check_jump(void);
bof3::i32 compat_check_party_walk(void);
bof3::i32 compat_check_party_modes(void);
bof3::u32 compat_check_area_collision();
bof3::u32 compat_check_actor_contact();
bof3::i32 compat_check_script_walk(void);
bof3::i32 compat_check_schedule(void);
bof3::i32 compat_check_contact(void);
bof3::i32 compat_check_world_map(void);
bof3::u32 compat_native_title_step(bof3::u32* phase, bof3::u32* ticks, bof3::u32 input);
bof3::i32 compat_target_side(bof3::i32 enemy, void* world, void (*reset)(void*, bool));
void compat_native_input_reset(bof3::u16 delay, bof3::u16 repeat_buttons);
bof3::u16 compat_native_input_repeat_step(bof3::u16 held, bof3::u16 pressed_masked, bof3::u16* out_delay,
                                          bof3::u16* out_repeat_buttons);
}
#endif

namespace bof3::compat {
namespace {

struct InputFrame {
    bof3::u16 held;
    bof3::u16 mask;
};

#ifdef COMPAT_NATIVE_INPUT
bool check_label_provider() {
    auto& labels = label_fixture();
    constexpr auto key = "inventory.item";
    std::array<bof3::u8, 17> buffer{};
    const auto resolves = [&](bof3::u32 index, bof3::u32 capacity, std::string_view expected,
                              bof3::u32 group = LABEL_INVENTORY) {
        buffer.fill(0x7f);
        const auto* text = session_menu_label(group, index, buffer.data(), capacity);
        return text == buffer.data() && std::ranges::equal(std::span{text, expected.size()}, expected) &&
               std::ranges::all_of(std::span{text + expected.size(), capacity - expected.size()},
                                   [](auto c) { return c == 0; }) &&
               (capacity == buffer.size() || buffer[capacity] == 0x7f);
    };
    if (labels.replace("unknown.key", "Item") || labels.replace(key, "") ||
        labels.replace(key, std::string_view{"A\0B", 3}) || session_menu_label(LABEL_COMMAND, 0, nullptr, 4) ||
        session_menu_label(LABEL_COMMAND, 0, buffer.data(), 0) || !resolves(999, 17, "") || !resolves(0, 17, "", ~0U))
        return false;
    for (const auto* value : {" ", "Punct!", "NonASCIIé", "Label 12345"}) {
        if (!labels.replace(key, value) || labels.get(key) != value || !resolves(0, 17, "ITEM")) return false;
    }
    if (!labels.replace("command.drop", "Leave") || !resolves(2, 17, "Drop", LABEL_COMMAND)) return false;
    labels.reset("command.drop");
    if (!labels.replace(key, "Potion") || !resolves(0, 7, "Potion") || !resolves(0, 6, "ITEM") || !resolves(0, 4, "") ||
        labels.get("equipment.item") != "ITEM" || MenuLabels{}.get(key) != "ITEM")
        return false;
    labels.reset(key);
    return resolves(0, 17, "ITEM");
}

bool check_target_side() {
    constexpr bof3::u16 chord = kPadLdown | kPadL1;
    for (const auto enemy : {0, 1}) {
        for (const auto delay : std::array<bof3::u16, 4>{0, 1, 3, 12}) {
            InputRepeat input{};
            input.repeat_delay = delay;
            input.repeat_buttons = chord;
            const auto controls = input.controls();
            compat_native_input_reset(delay, chord);
            if (!compat_target_side(enemy, controls.world, controls.reset) || input.repeat_buttons ||
                input.repeat_delay != delay)
                return false;
            for (const InputFrame frame : {InputFrame{chord, 0}, InputFrame{kPadLright, kPadLright}}) {
                bof3::u16 remaining{};
                bof3::u16 buttons{};
                const auto expected = compat_native_input_repeat_step(frame.held, frame.mask, &remaining, &buttons);
                if (controls.repeat(controls.world, frame.held, frame.mask) != expected ||
                    input.repeat_buttons != buttons || input.repeat_delay != remaining)
                    return false;
            }
        }
    }
    return true;
}

bool check_exit(bof3::u32 seed, bof3::u32 cursor, bool idle) {
    const auto expected = compat_menu_exit(seed, cursor, idle);
    ExitSample actual{};
    actual.seed = seed;
    std::ranges::copy(expected.rolls, actual.rolls);
    std::ranges::fill(actual.bonuses, 0xa5u);
    const auto draw = [&] {
        ++actual.count;
        actual.seed = actual.seed * 1103515245u + 12345u;
    };
    bool ordered = true;
    const auto rebuild = [&](bof3::u32 member) {
        const auto index = actual.rebuilt++;
        actual.order[index] = member;
        actual.before_rebuild[index] = actual.seed;
        actual.draws[index] = actual.count;
        // A hook must see the current member cleared and later members untouched.
        for (bof3::u32 i = 0; i < std::size(actual.bonuses); ++i) {
            if (actual.bonuses[i] != (i < actual.rebuilt * 5 ? 0u : 0xa5u)) ordered = false;
        }
    };
    const TitleChoice choice{.has_save = cursor != 255, .new_game = cursor != 0};
    const auto result = leave_start_menu(choice, idle, {actual.rolls, actual.bonuses, 5}, draw, rebuild);
    actual.destination = static_cast<bof3::u32>(result);
    if (ordered && actual == expected) return true;
    std::cerr << "Menu exit mismatch at seed " << seed << ", cursor " << cursor << ", idle " << idle << '\n';
    return false;
}

bool check_choice(bof3::u32 cards, bof3::u32 mask, bof3::u32 gates, bof3::u32 pressed, bof3::u32 lead) {
    TitleChoice choice;
    const auto a = cards / 4;
    const auto b = cards % 4;
    const auto scan = compat_choice_scan(a, b);
    const auto notice = choice.begin(static_cast<TitleChoice::Card>(a), static_cast<TitleChoice::Card>(b));
    if (scan.notice != static_cast<bof3::u32>(notice) || scan.has_save != choice.has_save) return false;

    const auto tick = [&](bof3::u32 edges, bool enabled = true, bool idle = true) {
        const auto expected = compat_choice_step(edges, mask, enabled, idle);
        const auto actual = choice.advance({enabled, (edges & 0x5000u) != 0, (edges & (mask | 0x0800u)) != 0, idle});
        const auto scene = 1u + static_cast<bof3::u32>(actual.destination);
        const auto phase = scene == 1 ? 3u + static_cast<bof3::u32>(choice.phase) : 0u;
        // Move (cue 1) precedes confirm (cue 5) when both edges arrive together.
        bof3::u32 cues = 0u;
        if (actual.moved)
            cues = actual.confirmed ? 15u : 1u;
        else
            cues = actual.confirmed ? 5u : 0u;
        return expected.scene == scene && expected.phase == phase && expected.cues == cues &&
               expected.cursor == (choice.has_save ? unsigned(choice.new_game) : 255u) && expected.top == choice.top &&
               expected.bottom == choice.bottom && expected.shade == (choice.slide_ticks * 16u) % 256;
    };
    for (bof3::u32 i = 0; i < 17; ++i) {
        if (!tick(0xffffu)) return false;
    }
    for (bof3::u32 i = 0; i < lead; ++i) {
        if (!tick(i == 0 ? 0x1000u : 0u)) return false;
    }
    if (!tick(pressed, (gates & 1u) != 0, (gates & 2u) != 0)) return false;
    if (choice.phase == TitleChoice::Phase::Pick && !tick(mask)) return false;
    return tick(0xffffu, true, false) && tick(0xffffu);
}

bool check_choices() {
    // All card pairs, two mappings, every direction/Start/Cross/Circle chord and both gates.
    for (bof3::u32 setup = 0; setup < 128; ++setup) {
        const auto mask = (setup & 4u) ? 0x20u : 0x40u;
        for (bof3::u32 keys = 0; keys < 128; ++keys) {
            const bof3::u32 pressed = ((keys & 15u) << 12) | ((keys & 16u) << 7) | (keys & 96u);
            for (bof3::u32 lead = 0; lead <= 8; ++lead) {
                if (check_choice(setup / 8, mask, setup % 4, pressed, lead)) continue;
                std::cerr << "Title choice mismatch at setup " << setup << ", keys " << keys << ", lead " << lead
                          << '\n';
                return false;
            }
        }
    }
    return true;
}

bool check_name_pick(NameEditor& editor, NamePickSample sample, bof3::u32 page, bof3::u32 buttons) {
    auto expected = sample;
    const auto repeated = buttons & (kPadDirectional | kPadL1 | kPadL2 | kPadR1 | kPadR2);
    compat_native_name_pick(&expected, page, repeated);

    constexpr bof3::usize length = sizeof(sample.name);
    editor.reset({sample.draft, length});
    editor.row = static_cast<bof3::usize>(static_cast<bof3::u8>(sample.row));
    editor.column = static_cast<bof3::usize>(static_cast<bof3::u8>(sample.column));
    editor.slot = sample.slot;
    const auto held = [repeated](bof3::u32 bit) { return (repeated & bit) != 0; };
    const auto edge = [&sample](bof3::u32 bit) { return (sample.pressed & bit) != 0; };
    const auto result = editor.advance({{compat_native_name_grid(page), 8 * 12}, 12, 2}, sample.name,
                                       {.up = held(kPadLup),
                                        .down = held(kPadLdown),
                                        .left = held(kPadLleft),
                                        .right = held(kPadLright),
                                        .choose = edge(kPadRdown),
                                        .next = edge(kPadRright) || held(kPadR1 | kPadR2),
                                        .back = edge(kPadRleft) || held(kPadL1 | kPadL2),
                                        .erase = edge(kPadRup),
                                        .start = edge(kPadStart)});
    constexpr std::array<bof3::u8, 7> ids{0, 0, 1, 3, 5, 6, 7};
    for (const auto cue : {result.movement, result.selection, result.edit}) {
        if (cue != NameEditor::Cue::None) sample.sounds[sample.count++] = ids[static_cast<bof3::u32>(cue)];
    }
    sample.row = static_cast<bof3::i8>(editor.row);
    sample.column = static_cast<bof3::i8>(editor.column);
    sample.slot = static_cast<bof3::u8>(editor.slot);
    std::ranges::copy(editor.draft, sample.draft);
    if (result.changed) sample.dimmed = 0;
    if (result.quit) {
        sample.step = 0;
        sample.substate = 1;
    }
    if (result.press_start) sample.pressed |= kPadStart;
    if (result.confirmed) {
        std::ranges::copy(editor.draft, sample.name);
        sample.fade = 1;
        ++sample.step;
    }
    return sample == expected;
}

bool check_name_editor() {
    NameEditor editor;
    constexpr bof3::u8 drafts[][6] = {{255, 255, 255, 255, 255, 1},
                                      {'A', 'B', 'C', 'D', 'E', 1},
                                      {255, 'A', 255, 0, 255, 0},
                                      {'A', 255, 'B', 255, 255, 1}};
    // Exercise every button chord on glyphs, both halves of wide commands and the empty cell left of Quit.
    for (bof3::u32 chord = 0; chord < 8192; ++chord) {
        const bof3::u32 buttons = (chord & 0xffu) | ((chord & 0x1f00u) << 3);
        for (const bof3::u32 cell : {0u, 11u, 29u, 35u, 46u, 59u, 69u, 70u, 83u}) {
            NamePickSample sample{};
            const auto& data = drafts[(chord + cell) % 4];
            std::ranges::copy_n(data, std::size(sample.draft), sample.draft);
            sample.dimmed = data[std::size(sample.draft)];
            constexpr std::array<bof3::u8, 5> kRyu{'R', 'y', 'u', 0u, 0u};
            std::ranges::copy(kRyu, sample.name);
            sample.row = static_cast<bof3::i8>(cell / 12);
            sample.column = static_cast<bof3::i8>(cell % 12);
            sample.slot = static_cast<bof3::u8>((chord + cell) % 5);
            sample.step = sample.substate = 2;
            sample.pressed = static_cast<bof3::u16>(buttons);
            if (!check_name_pick(editor, sample, 2, buttons)) {
                std::cerr << "Name entry cell " << cell << " buttons " << buttons << '\n';
                return false;
            }
        }
    }
    return true;
}

void advance_config_probe(ConfigProbe& frame) {
    ConfigMenu menu{
        .phase = static_cast<ConfigMenu::Phase>(frame.phase - 1),
        .row = frame.row,
        .timer = frame.timer,
        .new_game = frame.new_game != 0,
        .settings = {frame.message_speed, frame.window_style, frame.window_clut, frame.mono != 0, frame.auto_run != 0},
        .speeds = 3,
        .styles = 4,
        .colors = 4,
        .button_count = 6};
    const auto record = [&frame](bof3::u32 code) { frame.events = 16 * frame.events + code; };
    const auto step = [&](ConfigMenu::Input input) {
        const auto result = menu.advance(input);
        constexpr bof3::u32 cues[]{0, 1, 2, 3, 4, 5, 7};
        for (auto cue : {result.first, result.second, result.third}) {
            if (cue != ConfigMenu::Cue::None) record(cues[static_cast<bof3::u32>(cue)]);
        }
        return result;
    };
    const auto edge = [&frame](bof3::u32 bit) { return (frame.pressed & bit) != 0; };
    ConfigMenu::Input input{.left = edge(kPadLleft),
                            .right = edge(kPadLright),
                            .accept = edge(frame.masks[7]),
                            .cancel = edge(frame.masks[8]),
                            .start = edge(kPadStart)};
    if (frame.phase != 1) {
        constexpr std::array<bof3::u32, 6> slots{0, 1, 6, 2, 3, 4};
        std::array<bof3::u16, 6> bindings{};
        for (bof3::usize i = 0; i < slots.size(); ++i) bindings[i] = frame.masks[slots[i]];
        auto edit = input;
        edit.editing = true;
        edit.assignment = frame.pressed & (kPadL1 | kPadR1 | kPadRup | kPadRdown | kPadRleft | kPadRright);
        edit.bindings = bindings;
        const auto action = step(edit);
        if (menu.settings.mono != (frame.mono != 0)) record(menu.settings.mono ? 9 : 8);
        if (action.binding) {
            auto& target = frame.masks[slots[frame.row - 8u]];
            frame.masks[0] &= 0xfffcu;
            if (action.swap < slots.size()) frame.masks[slots[action.swap]] = target;
            target = action.binding;
            frame.masks[0] |= kPadL2 | kPadR2;
            frame.masks[7] |= kPadL2 | kPadR2;
        }
    }
    if (frame.phase != 2 || menu.phase != ConfigMenu::Phase::Bindings) {
        record(10);
        input.up = (frame.repeated & kPadLup) != 0;
        input.down = (frame.repeated & kPadLdown) != 0;
        if (frame.phase == 1) {
            input.left = (frame.repeated & kPadLleft) != 0;
            input.right = (frame.repeated & kPadLright) != 0;
        }
        if (step(input).reset) {
            const bof3::u16 defaults[]{kPadRdown | kPadL2 | kPadR2, kPadRright, kPadRleft, kPadR1, kPadL1};
            std::ranges::copy(defaults, frame.masks);
            frame.masks[6] = kPadRup;
            frame.muted = frame.hidden = 0;
        }
    }
    if (menu.phase == ConfigMenu::Phase::Close) frame.substep = 0;
    frame.phase = static_cast<bof3::u8>(1 + static_cast<bof3::u32>(menu.phase));
    frame.row = static_cast<bof3::u8>(menu.row);
    frame.timer = static_cast<bof3::u8>(menu.timer);
    frame.message_speed = static_cast<bof3::u8>(menu.settings.speed);
    frame.window_style = static_cast<bof3::u8>(menu.settings.style);
    frame.window_clut = static_cast<bof3::u8>(menu.settings.color);
    frame.mono = menu.settings.mono;
    frame.auto_run = menu.settings.auto_run;
}

bool check_config() {
    for (bof3::u32 chord = 0; chord < 8192; ++chord) {
        for (bof3::u8 row = 0; row < 14; ++row) {
            for (const bof3::i32 new_game : {0, 1}) {
                ConfigProbe sample{};
                if (row < 2)
                    sample.phase = 1;
                else if (row < 8)
                    sample.phase = 2;
                else
                    sample.phase = 3;
                sample.row = row;
                sample.timer = chord % 4;
                sample.substep = 2;
                sample.message_speed = static_cast<bof3::u8>(chord % 3);
                sample.window_style = row % 4;
                sample.window_clut = (chord >> 2) % 4;
                sample.mono = chord % 2;
                sample.auto_run = (chord >> 1) % 2;
                sample.hidden = sample.muted = 1;
                const bof3::u16 masks[]{67, 32, 8, 128, 4, 0, 16, 67, 32};
                std::ranges::copy(masks, sample.masks);
                sample.pressed = static_cast<bof3::u16>((chord & 255u) | ((chord & 0x1f00u) << 3));
                sample.repeated = static_cast<bof3::u16>((chord ^ (chord >> 9)) << 12);
                sample.new_game = new_game;
                auto expected = sample;
                compat_config_pick(&expected);
                advance_config_probe(sample);
                if (sample != expected) {
                    std::cerr << "Config row " << static_cast<bof3::u32>(row) << " buttons " << sample.pressed
                              << " repeat " << sample.repeated << " new game " << new_game << '\n';
                    return false;
                }
            }
        }
    }
    return true;
}

bool check_title_fades(bof3::i32 left, bof3::u32 start) {
    TitleFades fades;
    fades.begin();
    for (bof3::u32 tick = 0; tick < start + 130; ++tick) {
        if (tick == start) fades.open_prompt();
        const auto tiles = fades.advance(left);
        const auto expected = compat_title_fade(left, tick == 0, tick == start);
        const auto draw = [&](bof3::u32 alpha) {
            if (fades.prompt == TitleFades::Phase::Hidden) return 0u;
            return alpha + 256u * (alpha < 128);
        };
        if (std::ranges::equal(tiles, expected.tiles) && fades.scroll == expected.scroll &&
            fades.alpha == expected.alpha && static_cast<bof3::u32>(fades.mural) == expected.mural &&
            static_cast<bof3::u32>(fades.prompt) == expected.prompt && fades.prompt_open() == expected.open &&
            draw(fades.primary) == expected.labels && draw(fades.secondary) == expected.panels &&
            draw(fades.secondary) == expected.icons)
            continue;
        std::cerr << "Title fade diverged at tick " << tick << " with Start " << start << " and left " << left << '\n';
        return false;
    }
    return true;
}

bool check_title(bof3::u32 phase, bof3::u32 ticks, bof3::u32 input) {
    const auto set = [input](bof3::u32 mask) { return (input & mask) != 0; };
    TitleSequence title{static_cast<TitleSequence::Phase>(phase), ticks};
    // Both Start and Cross interrupt the attract sequence. Only Start can select the title prompt.
    const auto action = title.advance({.enabled = set(1),
                                       .start = set(2),
                                       .ready = set(4),
                                       .window_idle = set(8),
                                       .main_idle = set(16),
                                       .prompt_open = set(32) && !set(64 | 256),
                                       .mural_complete = set(64) && !set(256),
                                       .action = set(2) || set(128)});
    bof3::u32 next = phase;
    bof3::u32 remaining = ticks;
    const auto effect = compat_native_title_step(&next, &remaining, input);
    if (static_cast<bof3::u32>(title.phase) == next && title.remaining == remaining &&
        static_cast<bof3::u32>(action) == effect)
        return true;
    std::cerr << "Title phase/timer/input " << phase << '/' << ticks << '/' << input << " expected phase/timer/effect "
              << next << '/' << remaining << '/' << effect << " got " << static_cast<bof3::u32>(title.phase) << '/'
              << title.remaining << '/' << static_cast<bof3::u32>(action) << '\n';
    return false;
}
#endif

} // namespace

bof3::i32 run_input_tests() {
    using namespace bof3::compat;

#ifdef COMPAT_NATIVE_INPUT
    if (!compat_check_labels() || !check_label_provider()) {
        std::cerr << "Menu label lookup, drawing or replacement differs\n";
        return 1;
    }
    if (!check_target_side()) {
        std::cerr << "Battle target selection or repeat state differs from the original macro\n";
        return 1;
    }
    if (!compat_check_diary()) return 1;
    if (!compat_check_load_menu()) return 1;
    if (!compat_check_save_record()) return 1;
    if (!compat_check_contact()) return 1;
    if (!compat_check_encounters() || !compat_check_pace()) return 1;
    if (!compat_check_lineup() || !compat_check_formation()) return 1;
    if (!compat_check_world_map()) {
        std::cerr << "World map requests differ from the original dispatch\n";
        return 1;
    }
    if (!compat_check_jump() || !compat_check_cell_walk() || !compat_check_transit() || !compat_check_ladder() ||
        !compat_check_field() || !compat_check_actor() || !compat_check_walk_arrival() || !compat_check_party_walk() ||
        !compat_check_party_modes() || compat_check_area_collision() != 1'480'801u ||
        compat_check_actor_contact() != 512u || !compat_check_script_walk() || !compat_check_schedule() ||
        !check_schedule_policy() || !check_walk_ownership() || !compat_check_forage()) {
        std::cerr << "Field controls differ from the pinned leader handlers\n";
        return 1;
    }
    if (!check_config() || !check_name_editor() || !check_choices()) return 1;
    for (const auto seed : {0u, 1u, 0x12345678u, 0xffffffffu}) {
        for (const auto cursor : {0u, 1u, 255u}) {
            if (!check_exit(seed, cursor, false) || !check_exit(seed, cursor, true)) return 1;
        }
    }
    for (const bof3::i32 left : {0, -64, -160, -480}) {
        for (bof3::u32 start = 1; start <= 392; ++start) {
            if (!check_title_fades(left, start)) return 1;
        }
    }
    for (bof3::u32 phase = 0; phase <= static_cast<bof3::u32>(TitleSequence::Phase::Leave); ++phase) {
        for (const auto ticks : {1u, 2u, 360u, 900u}) {
            for (bof3::u32 input = 0; input < 512; ++input) {
                if (!check_title(phase, ticks, input)) return 1;
            }
        }
    }
#endif

    // 1. Edge press -> 11 silent hold frames -> frame 12 first repeat -> 3-frame repeat cadence -> release.
    {
        InputRepeatOracle oracle{};
#ifdef COMPAT_NATIVE_INPUT
        compat_native_input_reset(0u, 0u);
#endif
        bof3::u16 prev_held = 0u;
        const auto check_tick = [&](bof3::u16 held, bof3::u16 filter_mask, bof3::u16 expected_out,
                                    bof3::i32 tick_id) -> bool {
            const auto pressed = static_cast<bof3::u16>(held & static_cast<bof3::u16>(~prev_held));
            prev_held = held;
            const auto masked = static_cast<bof3::u16>(pressed & filter_mask);
            const bof3::u16 got = oracle.step(held, masked);
            if (got != expected_out) {
                std::cerr << "InputRepeatOracle mismatch at tick " << tick_id << ": got=" << got
                          << " expected=" << expected_out << '\n';
                return false;
            }
#ifdef COMPAT_NATIVE_INPUT
            bof3::u16 native_delay = 0u;
            bof3::u16 native_buttons = 0u;
            const bof3::u16 native_got = compat_native_input_repeat_step(held, masked, &native_delay, &native_buttons);
            if (native_got != got || native_delay != oracle.repeat_delay || native_buttons != oracle.repeat_buttons) {
                std::cerr << "INPUT_GetRepeatedButtons native mismatch at tick " << tick_id << ": native=" << native_got
                          << " oracle=" << got << " delay=(" << native_delay << "," << oracle.repeat_delay
                          << ") buttons=(" << native_buttons << "," << oracle.repeat_buttons << ")\n";
                return false;
            }
#endif
            return true;
        };

        // Hold Down for 25 frames: fires on frames 0, 12, 15, 18, 21, 24.
        for (bof3::i32 t = 0; t < 25; ++t) {
            const bool should_fire = (t == 0) || (t >= 12 && ((t - 12) % 3) == 0);
            if (!check_tick(kPadLdown, kPadDirectional, should_fire ? kPadLdown : 0u, t)) return 1;
        }
        // Release for 3 frames: zero output.
        for (bof3::i32 t = 25; t < 28; ++t) {
            if (!check_tick(0u, kPadDirectional, 0u, t)) return 1;
        }
        // Fresh press of Right: fires immediately, silent for 11 frames, repeats at +12.
        for (bof3::i32 t = 0; t < 16; ++t) {
            const bool should_fire = (t == 0) || (t == 12) || (t == 15);
            if (!check_tick(kPadLright, kPadDirectional, should_fire ? kPadLright : 0u, 100 + t)) return 1;
        }
        // Press non-repeatable face button while holding nothing: filtered out -> 0.
        if (!check_tick(0u, kPadDirectional, 0u, 200)) return 1;
        if (!check_tick(kPadRdown, kPadDirectional, 0u, 201)) return 1;
        if (!check_tick(kPadRdown, kPadDirectional, 0u, 202)) return 1;

        // Chord press (Left + L1) with directional+shoulder filter: repeats both until disjoint release.
        for (bof3::i32 t = 0; t < 15; ++t) {
            const auto chord = static_cast<bof3::u16>(kPadLleft | kPadL1);
            const auto mask = static_cast<bof3::u16>(kPadDirectional | kPadL1);
            const bool should_fire = (t == 0) || (t == 12);
            if (!check_tick(chord, mask, should_fire ? chord : 0u, 300 + t)) return 1;
        }
        // Drop L1 while still holding Left: repeat_buttons still overlaps held, so next repeat at +15 fires Left only!
        if (!check_tick(kPadLleft, static_cast<bof3::u16>(kPadDirectional | kPadL1), kPadLleft, 315)) return 1;
        // Mid-hold press of Up resets delay to 12 and immediately returns held chord (Left|Up).
        const auto chord2 = static_cast<bof3::u16>(kPadLleft | kPadLup);
        if (!check_tick(chord2, kPadDirectional, chord2, 316)) return 1;
        for (bof3::i32 t = 1; t < 12; ++t) {
            if (!check_tick(chord2, kPadDirectional, 0u, 316 + t)) return 1;
        }
        if (!check_tick(chord2, kPadDirectional, chord2, 328)) return 1;
    }

    // 2. Deterministic pseudo-random fuzzing across 2048 frames comparing C++ oracle vs verbatim C.
    {
        InputRepeatOracle oracle{};
#ifdef COMPAT_NATIVE_INPUT
        compat_native_input_reset(0u, 0u);
#endif
        constexpr std::array<InputFrame, 8> patterns{{
            {0u, kPadDirectional},
            {kPadLup, kPadDirectional},
            {kPadLdown, kPadDirectional},
            {kPadLleft, kPadDirectional},
            {kPadLright, kPadDirectional},
            {static_cast<bof3::u16>(kPadLup | kPadLright), kPadDirectional},
            {static_cast<bof3::u16>(kPadLdown | kPadR1), static_cast<bof3::u16>(kPadDirectional | kPadR1)},
            {kPadStart, kPadDirectional},
        }};
        bof3::u32 rng = 0x9E3779B9u;
        InputRepeat world{};
        const auto controls = world.controls();
        bof3::u16 prev = 0u;
        for (bof3::i32 step = 0; step < 2048; ++step) {
            rng = rng * 1664525u + 1013904223u;
            // Hold same pattern most frames to exercise long holds and repeat boundaries.
            const auto& pat =
                ((rng & 7u) == 0u) ? patterns[(rng >> 8u) % patterns.size()] : patterns[(rng >> 16u) & 3u];
            const bof3::u16 held = ((step % 19) < 16) ? pat.held : 0u;
            const auto pressed = static_cast<bof3::u16>(held & static_cast<bof3::u16>(~prev));
            prev = held;
            const auto masked = static_cast<bof3::u16>(pressed & pat.mask);
            // Battle clears the held mask. Save prompts clear the timer as well.
            if (step % 41 == 0) {
                const bool clear_delay = step % 82 == 0;
                controls.reset(controls.world, clear_delay);
                oracle.repeat_buttons = 0;
                if (clear_delay) oracle.repeat_delay = 0;
#ifdef COMPAT_NATIVE_INPUT
                compat_native_input_reset(oracle.repeat_delay, oracle.repeat_buttons);
#endif
            }
            const bof3::u16 got = oracle.step(held, masked);
            if (controls.repeat(controls.world, held, masked) != got || world.repeat_delay != oracle.repeat_delay ||
                world.repeat_buttons != oracle.repeat_buttons) {
                std::cerr << "World repeat mismatch at step " << step << '\n';
                return 1;
            }
#ifdef COMPAT_NATIVE_INPUT
            bof3::u16 nd = 0u;
            bof3::u16 nb = 0u;
            const bof3::u16 ng = compat_native_input_repeat_step(held, masked, &nd, &nb);
            if (ng != got || nd != oracle.repeat_delay || nb != oracle.repeat_buttons) {
                std::cerr << "INPUT_GetRepeatedButtons fuzz mismatch at step " << step << '\n';
                return 1;
            }
#endif
        }
    }

    return 0;
}

} // namespace bof3::compat
