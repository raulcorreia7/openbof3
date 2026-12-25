#include <bof3/systems/field/dialogue_choices.hpp>
#include <bof3/systems/field/dialogue_menu.hpp>
#include <bof3/systems/field/dialogue_pagination.hpp>
#include <bof3/systems/field/field_controls.hpp>
#include <bof3/systems/field/party_gather.hpp>
#include <bof3/systems/field/walk_dispatch.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace bof3 {

bool WalkDispatch::CornerExit(const Effects& fx, Actor start, Facing current_facing, Terrain& out) {
    const bool vertical_exit = fx.cell(Slot::First).kind == Kind::Exit;
    const bool horizontal_exit = fx.cell(Slot::Second).kind == Kind::Exit;
    if (vertical_exit && (current_facing == Facing::North || current_facing == Facing::South)) {
        out = fx.exit(Slot::First);
        return true;
    }
    if (horizontal_exit && IsHorizontal(current_facing)) {
        out = fx.exit(Slot::Second);
        return true;
    }
    if (vertical_exit || horizontal_exit) {
        fx.face(start.facing);
        fx.snap(vertical_exit ? Axis::Vertical : Axis::Horizontal);
        out = fx.exit(vertical_exit ? Slot::First : Slot::Second);
        return true;
    }
    return false;
}

bool WalkDispatch::CornerDiagonalBlocked(const Effects& fx, Target target) {
    using enum Axis;
    for (const auto axis : {Horizontal, Vertical}) {
        if (!WalkSteering::Diagonal(fx.read().facing)) break;
        if (fx.high(target, axis, Height::Crossing)) {
            fx.snap(Across(axis));
            return true;
        }
    }
    return false;
}

WalkDispatch::Terrain WalkDispatch::Corner(const Effects& fx, Actor start, Target target) {
    using enum Axis;
    fx.stage(start.wide, Row::Corner, Horizontal);
    if (fx.cell(Slot::Center).kind == Kind::Ladder) return Terrain::Jump;
    if (start.wide) {
        for (const auto side : {Slot::First, Slot::Second}) {
            if (fx.cell(side).kind != Kind::Ledge) continue;
            fx.snap(side == Slot::First ? Vertical : Horizontal);
            return Terrain::Climb;
        }
    }
    if (fx.resolve(start.wide)) return Terrain::Wall;
    const auto actor = fx.read();
    if (Terrain exited{}; (start.wide || !actor.world_map) && CornerExit(fx, start, actor.facing, exited))
        return exited;
    if (start.wide) {
        fx.redirect(target);
    } else if (CornerDiagonalBlocked(fx, target)) {
        return Terrain::Open;
    }
    return Terrain::Step;
}

WalkDispatch::Terrain WalkDispatch::Leading(const Effects& fx, bool wide, Axis axis, Target target) {
    fx.stage(wide, Row::Leading, axis);
    const auto cell = fx.cell(Slot::Center);
    if (cell.kind == Kind::Ladder) return Terrain::Jump;
    if (wide && cell.kind == Kind::Ledge) return Terrain::Climb;
    if (cell.kind == Kind::Blocked || (wide && cell.kind == Kind::Layer)) return Terrain::Wall;
    if (cell.kind == Kind::Exit) return fx.exit(Slot::Center);
    if (wide && fx.high(target, Across(axis), Height::Forward)) return Terrain::Wall;
    return Terrain::Step;
}

WalkDispatch::Terrain WalkDispatch::Slide(const Effects& fx, bool wide, Axis axis, Target target) {
    fx.stage(wide, Row::Offset, axis);
    const auto cell = fx.cell(Slot::Center);
    if (cell.kind == Kind::Ladder && (wide || axis == Axis::Horizontal)) return Terrain::Jump;
    if (!wide && cell.kind == Kind::Ledge) {
        fx.snap(axis);
        return Terrain::Climb;
    }
    const auto side = Across(axis);
    if (Blocked(cell)) fx.snap(side);
    if (fx.cell(Slot::Center).kind == Kind::Exit) {
        if (WalkSteering::Diagonal(fx.read().facing)) fx.snap(axis);
        return fx.exit(Slot::Center);
    }
    if (wide) {
        for (const auto probe : {Height::Forward, Height::Reverse}) {
            if (!WalkSteering::Diagonal(fx.read().facing)) break;
            if (fx.high(target, side, probe)) fx.snap(side);
        }
    }
    return Terrain::Step;
}

bool WalkDispatch::Obstructed(const Effects& fx, bool wide, Axis axis, Cell cell, Facing negative) {
    const auto positive = WalkSteering::Opposite(negative);
    if (wide) {
        const auto middle = axis == Axis::Horizontal ? Slot::RawX : Slot::RawY;
        if (cell.kind == Kind::Layer && fx.cell(middle).kind == Kind::Layer) return true;
        if (fx.cell(Slot::Middle).kind == Kind::Blocked || fx.avoid(axis, true, negative, {Kind::Blocked})) return true;
        constexpr Cell kPassage{Kind::Exit, WalkCells::Passage};
        return fx.avoid(axis, true, fx.cell(Slot::Middle) == kPassage ? positive : negative, kPassage);
    }
    if (cell.kind == Kind::Layer) return true;
    if (fx.avoid(axis, false, positive, {Kind::Blocked}) || fx.avoid(axis, false, positive, {Kind::Ledge})) return true;
    for (const auto variant : {WalkCells::Edge, WalkCells::Door, WalkCells::Passage, WalkCells::LadderEntry}) {
        if (fx.avoid(axis, false, negative, {Kind::Exit, variant})) return true;
    }
    return false;
}

WalkDispatch::Terrain WalkDispatch::Offset(const Effects& fx, bool wide, Axis axis, Target target) {
    fx.stage(wide, wide ? Row::Spread : Row::Offset, axis);
    const auto cell = fx.cell(Slot::Center);
    if (cell.kind == Kind::Ladder) return Terrain::Jump;
    if (cell.kind == Kind::Ledge) return Terrain::Climb;
    const auto negative = axis == Axis::Horizontal ? Facing::North : Facing::West;
    if (Blocked(cell)) {
        if (Obstructed(fx, wide, axis, cell, negative)) return Terrain::Wall;
        if (!wide) return axis == Axis::Horizontal ? Terrain::Step : Terrain::Open;
    }
    if (fx.cell(Slot::Center).kind == Kind::Exit) return fx.exit(Slot::Center);
    const auto side = Across(axis);
    if (fx.high(target, side, wide ? Height::Forward : Height::Offset))
        fx.face(negative);
    else if (wide && fx.high(target, side, Height::Reverse))
        fx.face(WalkSteering::Opposite(negative));
    else
        return Terrain::Step;
    return Terrain::Open;
}

WalkDispatch::Terrain WalkDispatch::Choose(const Effects& fx) {
    const auto start = fx.read();
    const bool wide = start.wide;
    if (start.bypass || (start.offset_x != wide && start.offset_y != wide)) return Terrain::Open;
    if (start.facing >= Facing::None) return Terrain::Wall;
    const auto target = fx.fill(wide);
    const auto actor = fx.read();
    const bool diagonal = WalkSteering::Diagonal(actor.facing);
    const auto travel = IsHorizontal(actor.facing) ? Axis::Horizontal : Axis::Vertical;
    if (actor.offset_x == wide && actor.offset_y == wide)
        return diagonal ? Corner(fx, start, target) : Leading(fx, wide, travel, target);

    const bool along_x = actor.offset_x && !actor.offset_y;
    const auto axis = along_x == wide ? Axis::Horizontal : Axis::Vertical;
    if (diagonal) return Slide(fx, wide, axis, target);
    if (travel != axis) return Terrain::Step;
    return Offset(fx, wide, axis, target);
}

void WalkDispatch::Impact(const FloorEffects& fx, u32 ticks) {
    const auto saved = fx.prepare();
    const auto terrain = fx.probe(WalkSteering::Opposite(saved));
    if (terrain != Terrain::Open && terrain != Terrain::Step)
        fx.clear(false);
    else if (fx.occupied())
        fx.clear(true);
    else {
        fx.begin();
        fx.debit();
        fx.move();
    }
    fx.apply();
    fx.flash(saved, ticks);
}

void WalkDispatch::React(Phase phase, u32 ticks, const FloorEffects& fx) {
    if (phase == Phase::Impact) {
        Impact(fx, ticks);
        return;
    }
    if (fx.moving()) {
        fx.move();
        if (!fx.debit()) fx.clear(false);
    }
    const u32 remaining = fx.remaining();
    if (remaining)
        fx.display(remaining - 1, remaining % 2 != 0, false);
    else
        fx.display(0, false, true);
}

namespace dialogue_menu {

bool HasAvailableChoice(std::span<const DialogueChoiceView> choices) noexcept {
    return std::ranges::any_of(
        choices, [](const DialogueChoiceView& choice) { return choice.state == DialogueChoiceState::Available; });
}

usize ResolveChoiceIndex(const DialogueFrame& frame, std::string_view selected_id, bool use_selected) noexcept {
    const usize total = frame.choices.size();
    usize previous = total;
    if (use_selected && !selected_id.empty()) {
        for (usize i = 0; i < total; ++i) {
            if (frame.choices[i].id == selected_id) {
                previous = i;
                break;
            }
        }
        if (previous < total && frame.choices[previous].state == DialogueChoiceState::Available) return previous;
        if (previous < total) {
            for (usize offset = 1; offset < total; ++offset) {
                const usize index = (previous + offset) % total;
                if (frame.choices[index].state == DialogueChoiceState::Available) return index;
            }
            return total;
        }
    }
    for (usize i = 0; i < total; ++i) {
        if (frame.choices[i].state == DialogueChoiceState::Available) return i;
    }
    return total;
}

ChoiceSlice BuildChoiceSlice(const DialogueFrame& frame, std::string_view selected_id, bool use_selected,
                             usize choices_per_page) noexcept {
    ChoiceSlice out{};
    out.has_available = HasAvailableChoice(frame.choices);
    const usize total = frame.choices.size();
    const usize selected = ResolveChoiceIndex(frame, selected_id, use_selected);
    out.selected = selected;
    if (total == 0) return out;

    usize first = 0;
    if (choices_per_page != 0 && selected < total) {
        first = (selected / choices_per_page) * choices_per_page;
    }
    const usize count = choices_per_page == 0 ? total - first : std::min(choices_per_page, total - first);
    out.first = first;
    out.items = frame.choices.subspan(first, count);
    out.pages = choices_per_page == 0 ? 1 : total / choices_per_page + (total % choices_per_page != 0 ? 1 : 0);
    out.page = choices_per_page == 0 ? 0 : first / choices_per_page;
    return out;
}

bool AdvanceChoiceSelection(const DialogueFrame& frame, std::string& selected_id, bool forward) {
    const usize total = frame.choices.size();
    const usize current = ResolveChoiceIndex(frame, selected_id, true);
    if (current >= total) return false;
    for (usize offset = 1; offset <= total; ++offset) {
        const usize index = forward ? (current + offset) % total : (current + total - offset % total) % total;
        if (frame.choices[index].state != DialogueChoiceState::Available) continue;
        if (index == current) return false;
        selected_id.assign(frame.choices[index].id);
        return true;
    }
    return false;
}

bool IsPresentable(const DialogueFrame& frame) noexcept {
    switch (frame.status) {
    case DialogueStatus::Blocked:
        return true;
    case DialogueStatus::Ended:
        return frame.kind == DialogueNodeKind::End;
    case DialogueStatus::Active:
        return frame.kind == DialogueNodeKind::Line || frame.kind == DialogueNodeKind::Choice;
    default:
        return false;
    }
}

TextPages PaginateText(std::string_view text, usize requested, usize lines_per_page) noexcept {
    const usize end = ContentEnd(text);
    if (end == 0) return {.text = {}, .index = 0, .count = 1};

    usize page = 0;
    usize start = 0;
    usize lines = 1;
    std::string_view slice{};
    std::string_view last{};
    for (usize i = 0; i < end; ++i) {
        const char ch = text[i];
        const bool feed = ch == '\f';
        const bool wrap = ch == '\n' && lines_per_page != 0 && lines >= lines_per_page;
        if (feed && i == start) {
            start = i + 1;
            lines = 1;
            continue;
        }
        if (!feed && !wrap) {
            if (ch == '\n') ++lines;
            continue;
        }

        const std::string_view current = text.substr(start, i - start);
        last = current;
        if (page == requested) slice = current;
        ++page;
        start = i + 1;
        lines = 1;
    }

    const std::string_view current = text.substr(start, end - start);
    last = current;
    if (page == requested) slice = current;
    const usize count = page + 1;
    const usize index = requested < count ? requested : count - 1;
    return {.text = index == requested ? slice : last, .index = index, .count = count};
}

} // namespace dialogue_menu

DialogueMenu::Mode DialogueMenu::CurrentMode(const DialogueFrame& frame) noexcept {
    switch (frame.status) {
    case DialogueStatus::Blocked:
        return Mode::Blocked;
    case DialogueStatus::Ended:
        return frame.kind == DialogueNodeKind::End ? Mode::Ended : Mode::Closed;
    case DialogueStatus::Active:
        if (frame.kind == DialogueNodeKind::Line) return Mode::Text;
        if (frame.kind == DialogueNodeKind::Choice) return Mode::Choices;
        return Mode::Closed;
    default:
        return Mode::Closed;
    }
}

void DialogueMenu::Reset() noexcept {
    m_bound = false;
    m_node.clear();
    m_selected_id.clear();
    m_status = DialogueStatus::Empty;
    m_blocked = DialogueBlock::None;
    m_kind = DialogueNodeKind::None;
    m_page = 0;
}

bool DialogueMenu::Resume(const DialogueFrame& frame) {
    Reset();
    if (!dialogue_menu::IsPresentable(frame)) return false;
    Bind(frame);
    return true;
}

DialogueMenu::Step DialogueMenu::Advance(const DialogueFrame& frame, Input input) {
    Sync(frame);
    Step out{.mode = CurrentMode(frame)};
    switch (out.mode) {
    case Mode::Closed:
        return out;
    case Mode::Blocked:
        if (input.cancel || input.confirm) Finish(out, Action::Close);
        return out;
    case Mode::Ended:
        if (input.cancel) {
            Finish(out, Action::Close);
            return out;
        }
        if (input.confirm) PageOr(out, frame, Action::Close);
        return out;
    case Mode::Text:
        if (input.cancel) {
            Finish(out, Action::Cancel);
            return out;
        }
        if (input.confirm) PageOr(out, frame, Action::Advance);
        return out;
    case Mode::Choices:
        return StepChoice(out, frame, input);
    }
    return out;
}

DialogueMenu::PageView DialogueMenu::Page(const DialogueFrame& frame) const noexcept {
    const usize requested = IsBound(frame) ? m_page : 0;
    const auto info = dialogue_menu::PaginateText(frame.text, requested, lines_per_page);
    return {
        .text = info.text,
        .page = info.index,
        .pages = info.count,
        .first = info.index == 0,
        .last = info.index + 1 >= info.count,
    };
}

DialogueMenu::ChoiceView DialogueMenu::Choices(const DialogueFrame& frame) const noexcept {
    const bool bound = IsBound(frame);
    const usize requested = bound ? m_page : 0;
    const auto info = dialogue_menu::PaginateText(frame.text, requested, lines_per_page);
    const auto slice = dialogue_menu::BuildChoiceSlice(frame, m_selected_id, bound, choices_per_page);
    return {
        .items = slice.items,
        .first = slice.first,
        .selected = slice.selected,
        .page = slice.page,
        .pages = slice.pages,
        .open = info.index + 1 >= info.count && !frame.choices.empty(),
        .has_available = slice.has_available,
    };
}

std::string_view DialogueMenu::SelectedChoice(const DialogueFrame& frame) const noexcept {
    const usize index = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, IsBound(frame));
    return index < frame.choices.size() ? frame.choices[index].id : std::string_view{};
}

bool DialogueMenu::IsBound(const DialogueFrame& frame) const noexcept {
    return m_bound && m_status == frame.status && m_blocked == frame.blocked && m_kind == frame.kind &&
           std::string_view(m_node) == frame.node_id;
}

void DialogueMenu::Bind(const DialogueFrame& frame) {
    m_bound = true;
    m_status = frame.status;
    m_blocked = frame.blocked;
    m_kind = frame.kind;
    if (std::string_view(m_node) != frame.node_id) m_node.assign(frame.node_id);
}

void DialogueMenu::Sync(const DialogueFrame& frame) {
    if (!IsBound(frame)) {
        Bind(frame);
        ClearProgress();
    }
    const usize count = dialogue_menu::PaginateText(frame.text, 0, lines_per_page).count;
    if (m_page >= count) m_page = count - 1;
    if (frame.status != DialogueStatus::Active || frame.kind != DialogueNodeKind::Choice) m_selected_id.clear();
}

void DialogueMenu::ClearProgress() noexcept {
    m_page = 0;
    m_selected_id.clear();
}

void DialogueMenu::Finish(Step& out, Action action) noexcept {
    ClearProgress();
    out.action = action;
}

void DialogueMenu::PageOr(Step& out, const DialogueFrame& frame, Action final_action) noexcept {
    const auto info = dialogue_menu::PaginateText(frame.text, m_page, lines_per_page);
    if (info.index + 1 < info.count) {
        m_page = info.index + 1;
        out.action = Action::Page;
        out.moved = true;
        return;
    }
    Finish(out, final_action);
}

DialogueMenu::Step DialogueMenu::StepChoice(Step& out, const DialogueFrame& frame, Input input) {
    out.has_choices = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, true) < frame.choices.size();
    if (input.cancel) {
        Finish(out, Action::Cancel);
        return out;
    }

    const auto info = dialogue_menu::PaginateText(frame.text, m_page, lines_per_page);
    if (info.index + 1 < info.count) {
        if (input.confirm) {
            m_page = info.index + 1;
            out.action = Action::Page;
            out.moved = true;
        }
        return out;
    }

    if (input.confirm) {
        const usize index = dialogue_menu::ResolveChoiceIndex(frame, m_selected_id, true);
        if (index < frame.choices.size()) {
            out.action = Action::Choose;
            out.choice_id = frame.choices[index].id;
            ClearProgress();
        }
        return out;
    }
    if (input.up || input.down) {
        out.moved = dialogue_menu::AdvanceChoiceSelection(frame, m_selected_id, !input.up);
    }
    return out;
}

PartyGather::Plan PartyGather::AdvanceDrop(const State& s) const noexcept {
    if (slot && !s.previous_ready) return {};
    if (slot == 1 && s.count == 1) return {Action::Land, slot, true};
    if (slot >= s.count) return {};
    return {Action::Drop, slot + 1, s.count > 1 && slot + 1 == s.count};
}

PartyGather::Plan PartyGather::AdvanceFollow(const State& s) const noexcept {
    if (!slot) return {Action::Leader, 1, s.count == 1};
    if (std::abs(s.leader.x - origin.x) < follow_distance && std::abs(s.leader.y - origin.y) < follow_distance)
        return {};
    const auto next = slot + s.count - 1;
    return {Action::Followers, next, next == s.count};
}

PartyGather::Plan PartyGather::AdvanceStep(const State& s) const noexcept {
    if (slot >= s.count) return {};
    if (slot && s.previous_skipped) {
        if (slot > 1 && !s.leader_ready) return {};
    } else if (slot && !s.skipped && !s.previous_ready) {
        return {};
    }
    auto action = Action::Skip;
    if (!s.skipped) {
        action = s.forward ? Action::LadderForward : Action::LadderBack;
        if (mode == Mode::Walk) action = Action::Walk;
    }
    return {action, slot + 1, slot + 1 == s.count};
}

PartyGather::Plan PartyGather::Advance(const State& s) const noexcept {
    if (!active || s.count == 0) return {};
    if (mode == Mode::Drop) return AdvanceDrop(s);
    if (mode == Mode::Follow) return AdvanceFollow(s);
    return AdvanceStep(s);
}

u32 FieldControls::DefaultDirections(u32 keys, bool confused) noexcept {
    if (!confused) return keys;
    return ((keys & (Up | Right)) << 2) | ((keys & (Down | Left)) >> 2);
}

FieldControls::Facing FieldControls::DefaultFace(u32 keys) noexcept {
    switch (keys) {
    case Up:
        return Facing::NorthWest;
    case Up | Right:
        return Facing::North;
    case Right:
        return Facing::NorthEast;
    case Right | Down:
        return Facing::East;
    case Down:
        return Facing::SouthEast;
    case Down | Left:
        return Facing::South;
    case Left:
        return Facing::SouthWest;
    case Left | Up:
        return Facing::West;
    default:
        return Facing::None;
    }
}

FieldControls::Pace FieldControls::DefaultPace(Speed state) noexcept {
    if (state.poisoned) return Pace::Walk;
    if (state.locked) return Pace::Keep;
    return state.walk_only || state.auto_run == static_cast<u32>(state.held) ? Pace::Walk : Pace::Run;
}

FieldControls::Stride FieldControls::DefaultStride(u32 ticks, bool running) noexcept {
    return Stride{ticks ? ticks - 1 : 0, ticks == 0, ticks && running};
}

} // namespace bof3
