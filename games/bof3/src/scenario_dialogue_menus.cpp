#include <bof3/scenario_dialogue_menus.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace bof3 {

namespace {

[[nodiscard]] Str substitute_vars(StrView text, StrView hero_name, i64 zenny) {
    Str out(text);
    const auto replace_all = [&](StrView token, StrView value) {
        usize pos = 0;
        while ((pos = out.find(token, pos)) != Str::npos) {
            out.replace(pos, token.size(), value);
            pos += value.size();
        }
    };
    replace_all("{hero_name}", hero_name);
    replace_all("{zenny}", std::to_string(zenny));
    return out;
}

} // namespace

// --- RW-01 & RW-02 ---

void GameModeMachine::transition_to(GameMode next) noexcept {
    prev_mode = mode;
    mode = next;
    ++transitions;
}

void GameModeMachine::set_hero_name(StrView utf8_name) {
    if (!utf8_name.empty()) hero_name = Str(utf8_name);
}

// --- RW-03 ---

void InputRepeatState::register_default_bindings() {
    key_bindings.clear();
    key_bindings[13u] = InputAction::Confirm;
    key_bindings[27u] = InputAction::Cancel;
    key_bindings[9u] = InputAction::Menu;
    key_bindings[38u] = InputAction::Up;
    key_bindings[40u] = InputAction::Down;
    key_bindings[37u] = InputAction::Left;
    key_bindings[39u] = InputAction::Right;
    key_bindings[32u] = InputAction::FieldAction;
    key_bindings[16u] = InputAction::Dash;
}

void InputRepeatState::bind_key(u32 key_code, InputAction action) {
    key_bindings[key_code] = action;
}

Opt<InputAction> InputRepeatState::resolve_key(u32 key_code) const noexcept {
    const auto it = key_bindings.find(key_code);
    if (it == key_bindings.end()) return std::nullopt;
    return it->second;
}

void InputRepeatState::reset_action(InputAction action) noexcept {
    const auto key = static_cast<u8>(action);
    held_ticks.erase(key);
    held_remaining_sec.erase(key);
}

void InputRepeatState::reset_all() noexcept {
    held_ticks.clear();
    held_remaining_sec.clear();
}

bool InputRepeatState::step_action(InputAction action, bool pressed) {
    const auto key = static_cast<u8>(action);
    if (!pressed) {
        held_ticks[key] = 0u;
        return false;
    }
    const u32 count = held_ticks[key];
    held_ticks[key] = count + 1u;
    if (count == 0u) return true;
    if (count < initial_delay_ticks) return false;
    return ((count - initial_delay_ticks) % std::max<u32>(repeat_interval_ticks, 1u)) == 0u;
}

bool InputRepeatState::step_action_dt(InputAction action, bool pressed, f32 dt) {
    const auto key = static_cast<u8>(action);
    if (!pressed) {
        held_remaining_sec.erase(key);
        return false;
    }
    const auto it = held_remaining_sec.find(key);
    if (it == held_remaining_sec.end()) {
        held_remaining_sec.emplace(key, initial_delay_sec);
        return true;
    }
    if (!std::isfinite(dt) || dt <= 0.0f) return false;
    it->second -= dt;
    if (it->second <= 1e-4f) {
        it->second = std::max(0.0f, it->second + std::max(repeat_interval_sec, 1e-3f));
        return true;
    }
    return false;
}

// --- RW-04 ---

void FlagStore::set(StrId key, i32 val) {
    values[key] = val;
}

i32 FlagStore::get(StrId key, i32 fallback) const noexcept {
    const auto it = values.find(key);
    return it == values.end() ? fallback : it->second;
}

bool FlagStore::has(StrId key) const noexcept {
    return values.contains(key);
}

void ScenarioProgress::mark_completed(StrView scenario_id) {
    if (!is_completed(scenario_id)) {
        completed_scenarios.emplace_back(scenario_id);
    }
}

bool ScenarioProgress::is_completed(StrView scenario_id) const noexcept {
    return std::ranges::any_of(completed_scenarios, [scenario_id](const Str& s) { return s == scenario_id; });
}

// --- RW-05 ---

void PlayClock::step(f64 dt) noexcept {
    if (dt > 0.0) {
        total_seconds += dt;
        ++total_ticks;
    }
}

void FadeState::fade_to(f32 target, f32 rate) noexcept {
    target_alpha = std::clamp(target, 0.0f, 1.0f);
    rate_per_sec = std::max(rate, 0.01f);
}

void FadeState::step(f32 dt) noexcept {
    if (dt <= 0.0f) return;
    const f32 delta = target_alpha - alpha;
    const f32 step_val = rate_per_sec * dt;
    if (std::abs(delta) <= step_val) {
        alpha = target_alpha;
    } else {
        alpha += (delta > 0.0f ? step_val : -step_val);
    }
}

// --- RW-06 ---

void SceneDispatch::push_return_point(StrView area_id, Vec3 pos) {
    return_stack.push_back(ReturnPoint{Str(area_id), pos});
}

Opt<ReturnPoint> SceneDispatch::pop_return_point() {
    if (return_stack.empty()) return std::nullopt;
    ReturnPoint top = std::move(return_stack.back());
    return_stack.pop_back();
    return top;
}

void SceneDispatch::trigger_gene_found(StrView gene_id) {
    gene_banners_shown.emplace_back(gene_id);
}

void SceneDispatch::advance_chapter(ScenarioProgress& progress, StrView next_scenario_id) {
    if (!progress.active_scenario_id.empty()) {
        progress.mark_completed(progress.active_scenario_id);
    }
    ++progress.chapter_index;
    progress.active_scenario_id = Str(next_scenario_id);
}

// --- RW-22 & RW-23 ---

void DialogueSession::open(StrView speaker_name, StrView raw_utf8_text, StrView hero_name, i64 zenny,
                           usize page_chars) {
    speaker = Str(speaker_name);
    pages.clear();
    const Str expanded = substitute_vars(raw_utf8_text, hero_name, zenny);
    const usize chunk = std::max<usize>(page_chars, 1u);
    usize start = 0;
    usize lines = 1;
    usize chars = 0;
    for (usize pos = 0; pos < expanded.size(); ++pos) {
        const char ch = expanded[pos];
        if (ch == '\f' || (ch == '\n' && lines == 4)) {
            if (pos > start) pages.push_back(expanded.substr(start, pos - start));
            start = pos + 1;
            lines = 1;
            chars = 0;
            continue;
        }
        if ((static_cast<u8>(ch) & 0xc0u) == 0x80u) continue;
        if (chars == chunk) {
            pages.push_back(expanded.substr(start, pos - start));
            start = pos;
            chars = 0;
            lines = 1;
        }
        if (ch == '\n') ++lines;
        ++chars;
    }
    if (start < expanded.size()) pages.push_back(expanded.substr(start));
    if (pages.empty()) pages.emplace_back();
    current_page = 0u;
    revealed_chars = 0u;
    waiting_confirm = false;
    active = true;
}

void DialogueSession::step_typewriter(usize chars_per_tick) noexcept {
    if (!active || current_page >= pages.size()) return;
    const auto& page = pages[current_page];
    usize remaining = std::max<usize>(chars_per_tick, 1u);
    while (revealed_chars < page.size() && remaining != 0) {
        ++revealed_chars;
        while (revealed_chars < page.size() && (static_cast<u8>(page[revealed_chars]) & 0xc0u) == 0x80u)
            ++revealed_chars;
        --remaining;
    }
    waiting_confirm = revealed_chars == page.size();
}

bool DialogueSession::advance_page() noexcept {
    if (!active) return false;
    if (current_page + 1u < pages.size()) {
        ++current_page;
        revealed_chars = 0u;
        waiting_confirm = false;
        return true;
    }
    active = false;
    waiting_confirm = false;
    return false;
}

StrView DialogueSession::current_page_text() const noexcept {
    if (!active || current_page >= pages.size()) return {};
    return pages[current_page];
}

void DialogueChoice::open(std::vector<Str> choices, usize max_visible_rows) {
    options = std::move(choices);
    cursor = 0u;
    scroll_offset = 0u;
    visible_rows = std::max<usize>(max_visible_rows, 1u);
    committed_choice = std::nullopt;
    active = !options.empty();
}

void DialogueChoice::move_cursor(i32 delta) noexcept {
    if (!active || options.empty()) return;
    const i64 n = static_cast<i64>(options.size());
    i64 next = (static_cast<i64>(cursor) + delta) % n;
    if (next < 0) next += n;
    cursor = static_cast<usize>(next);
    if (cursor < scroll_offset) {
        scroll_offset = cursor;
    } else if (cursor >= scroll_offset + visible_rows) {
        scroll_offset = cursor - visible_rows + 1u;
    }
}

usize DialogueChoice::commit() noexcept {
    committed_choice = cursor;
    active = false;
    return cursor;
}

// --- RW-24 ---

void LocaleCatalog::register_13_language_defaults() {
    set_entry("en", "title.start", "New Game");
    set_entry("ja", "title.start", "\xE3\x81\xAF\xE3\x81\x98\xE3\x82\x81\xE3\x81\x8B\xE3\x82\x89");
    set_entry("ko", "title.start", "\xEC\xB2\x98\xEC\x9D\x8C\xEB\xB6\x80\xED\x84\xB0");
    set_entry("zh_hans", "title.start", "\xE6\x96\xB0\xE6\xB8\xB8\xE6\x88\x8F");
    set_entry("zh_hant", "title.start", "\xE6\x96\xB0\xE9\x81\x8A\xE6\x88\xB2");
    set_entry("ar", "title.start", "\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9 \xD8\xAC\xD8\xAF\xD9\x8A\xD8\xAF\xD8\xA9");
    set_entry("he", "title.start", "\xD7\x9E\xD7\xA9\xD7\x97\xD7\xA7 \xD7\x97\xD7\x93\xD7\xA9");
    set_entry("hi", "title.start", "\xE0\xA4\xA8\xE0\xA4\xAF\xE0\xA4\xBE \xE0\xA4\x96\xE0\xA5\x87\xE0\xA4\xB2");
    set_entry("th", "title.start",
              "\xE0\xB9\x80\xE0\xB8\xA3\xE0\xB8\xB4\xE0\xB9\x88\xE0\xB8\xA1\xE0\xB9\x80\xE0\xB8\x81\xE0\xB8\xA1");
    set_entry("ru", "title.start", "\xD0\x9D\xD0\xBE\xD0\xB2\xD0\xB0\xD1\x8F \xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0");
    set_entry("el", "title.start",
              "\xCE\x9D\xCE\xAD\xCE\xBF \xCF\x80\xCE\xB1\xCE\xB9\xCF\x87\xCE\xBD\xCE\xAF\xCE\xB4\xCE\xB9");
    set_entry("vi", "title.start", "Tr\xC3\xB2 ch\xC6\xA1i m\xE1\xBB\x9Bi");
    set_entry("de", "title.start", "Neues Spiel");
}

void LocaleCatalog::set_locale(StrView locale_code) {
    active_locale = Str(locale_code);
}

void LocaleCatalog::set_entry(StrView locale_code, StrView key, StrView utf8_value) {
    tables[Str(locale_code)][Str(key)] = Str(utf8_value);
}

StrView LocaleCatalog::get(StrView key) const {
    if (const auto lit = tables.find(active_locale); lit != tables.end()) {
        if (const auto kit = lit->second.find(Str(key)); kit != lit->second.end()) {
            return kit->second;
        }
    }
    if (const auto eit = tables.find("en"); eit != tables.end()) {
        if (const auto kit = eit->second.find(Str(key)); kit != eit->second.end()) {
            return kit->second;
        }
    }
    return {};
}

// --- RW-20 & RW-21 ---

void ScenarioScheduler::start(ScenarioScript script) {
    threads.push_back(ScenarioThread{std::move(script), 0u, 0u, false});
}

void ScenarioScheduler::step(ScenarioContext& ctx) {
    for (ScenarioThread& th : threads) {
        if (th.finished) continue;
        if (th.wait_frames > 0u) {
            --th.wait_frames;
            continue;
        }
        if ((ctx.dialogue != nullptr && ctx.dialogue->active) || (ctx.choice != nullptr && ctx.choice->active)) {
            continue;
        }

        bool yielded = false;
        while (th.ip < th.script.ops.size() && !yielded) {
            const ScenarioOp& op = th.script.ops[th.ip++];
            switch (op.kind) {
            case ScenarioOpKind::WaitFrames:
                th.wait_frames = static_cast<u32>(std::max(op.arg_i32, 0));
                yielded = true;
                break;
            case ScenarioOpKind::SetFlag:
                if (ctx.flags != nullptr) ctx.flags->set(op.key, op.arg_i32);
                break;
            case ScenarioOpKind::BranchFlag:
                if (ctx.flags != nullptr && ctx.flags->get(op.key) == op.arg_i32) {
                    th.ip = op.branch_target;
                }
                break;
            case ScenarioOpKind::ShowDialogue:
                if (ctx.dialogue != nullptr) {
                    ctx.dialogue->open(op.text, op.choices.empty() ? StrView{} : StrView{op.choices[0]}, ctx.hero_name,
                                       ctx.zenny);
                    yielded = true;
                }
                break;
            case ScenarioOpKind::ShowChoice:
                if (ctx.choice != nullptr) {
                    auto choices = op.choices;
                    for (auto& choice : choices) choice = substitute_vars(choice, ctx.hero_name, ctx.zenny);
                    ctx.choice->open(std::move(choices));
                    yielded = true;
                }
                break;
            case ScenarioOpKind::MoveActor:
            case ScenarioOpKind::FaceActor:
                break;
            case ScenarioOpKind::SpawnActor:
                ctx.spawned_actors.push_back(op.text);
                break;
            case ScenarioOpKind::PlaySound:
                ctx.played_sounds.push_back(op.key);
                break;
            case ScenarioOpKind::TintScreen:
                if (ctx.fade != nullptr) ctx.fade->fade_to(static_cast<f32>(op.arg_i32) / 100.0f);
                break;
            case ScenarioOpKind::WarpArea:
                if (ctx.area != nullptr) {
                    ctx.area->area_id = op.text;
                    ctx.area->player_pos = op.vec;
                }
                break;
            case ScenarioOpKind::AdvanceChapter:
                if (ctx.progress != nullptr) {
                    ctx.progress->mark_completed(ctx.progress->active_scenario_id);
                    ctx.progress->chapter_index = static_cast<u32>(std::max(op.arg_i32, 0));
                    ctx.progress->active_scenario_id = op.text;
                }
                break;
            case ScenarioOpKind::CallLuau:
                if (ctx.luau != nullptr) {
                    if (const auto res = ctx.luau->eval_mod_chunk("scenario", op.text, op.text); res.has_value()) {
                        ++ctx.luau_calls_succeeded;
                    }
                }
                break;
            }
        }
        if (!yielded && th.ip >= th.script.ops.size()) {
            th.finished = true;
        }
    }
}

bool ScenarioScheduler::all_finished() const noexcept {
    return std::ranges::all_of(threads, [](const ScenarioThread& t) { return t.finished; });
}

void ScenarioRegistry::register_default_scenarios() {
    chapters.clear();
    static constexpr std::array<std::pair<StrView, StrView>, 25> kScenarios{{
        {"scena00", "Dauna Mine Intro"},
        {"scena01", "Cedar Woods & Rei/Teepo"},
        {"scena02", "McNeil Village Heist"},
        {"scena03", "Bunyan Camp & Balio/Sunder"},
        {"scena04", "Mt. Glaus & Nue"},
        {"scena05", "Wyndia Castle & Nina"},
        {"scena06", "Momo's Tower"},
        {"scena07", "Plant & Peco"},
        {"scena08", "Arena & Contest"},
        {"scena09", "Angel Tower & Garr"},
        {"scena10", "Time Skip & Dauna"},
        {"scena11", "Checkpoint & Momo"},
        {"scena12", "Rhapala & Beyd"},
        {"scena13", "Fairy Village & Dolphin"},
        {"scena14", "Lighthouse & Black Ship"},
        {"scena15", "Outer Sea Crossing"},
        {"scena16", "Combined Shrine"},
        {"scena17", "Dragnier Underground"},
        {"scena18", "Desert of Death & Oasis"},
        {"scena19", "Caer Xhan & Myria Station"},
        {"sce10eff", "Time Skip Effect"},
        {"sce15ef0", "Outer Sea Wave Effect 0"},
        {"sce15ef1", "Outer Sea Wave Effect 1"},
        {"sce15ef2", "Outer Sea Wave Effect 2"},
        {"sce15ef3", "Outer Sea Wave Effect 3"},
    }};
    chapters.reserve(kScenarios.size());
    for (u32 i = 0; i < kScenarios.size(); ++i) {
        const auto& [id, title] = kScenarios[i];
        register_chapter(
            ScenarioChapterDef{Str(id), Str(title), i, StrId{Str(id) + ".start"}, StrId{Str(id) + ".done"}});
    }
}

void ScenarioRegistry::register_chapter(ScenarioChapterDef def) {
    chapters.push_back(std::move(def));
}

const ScenarioChapterDef* ScenarioRegistry::find(StrView id) const noexcept {
    const auto it = std::ranges::find_if(chapters, [id](const ScenarioChapterDef& c) { return c.id == id; });
    return it == chapters.end() ? nullptr : &(*it);
}

// --- RW-32 ---

void MenuRouter::push(MenuScreenKind screen) {
    stack.push_back(screen);
}

bool MenuRouter::pop() {
    if (stack.empty()) return false;
    stack.pop_back();
    if (stack.empty() || stack.back() != MenuScreenKind::Custom) {
        active_custom_id = {};
    }
    return true;
}

void MenuRouter::register_custom_screen(StrId id, Str title) {
    custom_screens[id] = std::move(title);
}

bool MenuRouter::open_custom_screen(StrId id) {
    if (!custom_screens.contains(id)) return false;
    active_custom_id = id;
    stack.push_back(MenuScreenKind::Custom);
    return true;
}

MenuScreenKind MenuRouter::current() const noexcept {
    return stack.empty() ? MenuScreenKind::None : stack.back();
}

MenuPanelRect MenuRouter::compute_panel_layout(u32 viewport_w, u32 viewport_h) noexcept {
    const auto vw = static_cast<f32>(std::max<u32>(viewport_w, 1u));
    const auto vh = static_cast<f32>(std::max<u32>(viewport_h, 1u));
    const f32 margin = std::clamp(std::min(vw, vh) * 0.04f, 12.0f, 48.0f);
    const f32 max_panel_w = std::min(vw - 2.0f * margin, 1600.0f);
    const f32 max_panel_h = std::min(vh - 2.0f * margin, 1200.0f);
    return MenuPanelRect{(vw - max_panel_w) * 0.5f, (vh - max_panel_h) * 0.5f, max_panel_w, max_panel_h};
}

} // namespace bof3
