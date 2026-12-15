#include <bof3/scenario_dialogue_menus.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>

namespace bof3 {

namespace {

[[nodiscard]] Str substitute_vars(StrView text, StrView hero_name, i64 zenny, Span<const i32> script_vars = {}) {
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
    static constexpr std::array<StrView, 4> kVarTokens{"{var:0}", "{var:1}", "{var:2}", "{var:3}"};
    for (usize i = 0; i < kVarTokens.size(); ++i) {
        if (out.find(kVarTokens[i]) == Str::npos) continue;
        const i32 val = i < script_vars.size() ? script_vars[i] : 0;
        replace_all(kVarTokens[i], std::to_string(val));
    }
    return out;
}

[[nodiscard]] Opt<Vec4> parse_color_tag(StrView name) noexcept {
    if (name == "gold") return Vec4{1.0f, 0.84f, 0.52f, 1.0f};
    if (name == "red") return Vec4{1.0f, 0.36f, 0.32f, 1.0f};
    if (name == "cyan") return Vec4{0.45f, 0.93f, 0.98f, 1.0f};
    if (name == "green") return Vec4{0.45f, 0.96f, 0.62f, 1.0f};
    if (name == "white") return Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    return std::nullopt;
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

void InputRepeatState::reset_action(InputAction action) {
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

void ScreenEffectState::trigger_flash(Vec4 color, f32 alpha, f32 decay, engine::sim::BlendMode mode) noexcept {
    flash_color = color;
    flash_alpha = std::clamp(alpha, 0.0f, 1.0f);
    flash_decay = std::max(decay, 0.01f);
    blend = mode;
}

void ScreenEffectState::set_tint(Vec4 rgba, engine::sim::BlendMode mode) noexcept {
    tint_rgba = rgba;
    blend = mode;
}

void ScreenEffectState::clear() noexcept {
    tint_rgba = {0.0f, 0.0f, 0.0f, 0.0f};
    flash_alpha = 0.0f;
    blend = engine::sim::BlendMode::Alpha;
}

void ScreenEffectState::step(f32 dt) noexcept {
    if (dt <= 0.0f || flash_alpha <= 0.0f) return;
    flash_alpha = std::max(0.0f, flash_alpha - flash_decay * dt);
}

bool ScreenEffectState::active() const noexcept {
    return tint_rgba.a > 0.001f || flash_alpha > 0.001f;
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

void DialogueSession::open(StrView speaker_name, StrView raw_utf8_text, StrView hero_name, i64 zenny, usize page_chars,
                           Span<const i32> script_vars) {
    speaker = Str(speaker_name);
    pages.clear();
    page_waits.clear();
    page_colors.clear();
    const Str expanded = substitute_vars(raw_utf8_text, hero_name, zenny, script_vars);
    const usize chunk = std::max<usize>(page_chars, 1u);

    Str buf;
    std::vector<DialogueWaitStop> waits;
    Vec4 active_color{1.0f, 1.0f, 1.0f, 1.0f};
    usize lines = 1;
    usize chars = 0;

    const auto flush_page = [&]() {
        pages.push_back(std::move(buf));
        page_waits.push_back(std::move(waits));
        page_colors.push_back(active_color);
        buf.clear();
        waits.clear();
        lines = 1;
        chars = 0;
    };

    usize pos = 0;
    while (pos < expanded.size()) {
        if (expanded[pos] == '{') {
            const usize close = expanded.find('}', pos + 1u);
            if (close != Str::npos) {
                const StrView tag = StrView{expanded}.substr(pos + 1u, close - pos - 1u);
                if (tag.starts_with("wait:")) {
                    const StrView num = tag.substr(5u);
                    u32 ticks = 0u;
                    const auto res = std::from_chars(num.data(), num.data() + num.size(), ticks);
                    if (res.ec == std::errc{} && res.ptr == num.data() + num.size()) {
                        waits.push_back(DialogueWaitStop{buf.size(), ticks});
                        pos = close + 1u;
                        continue;
                    }
                } else if (tag.starts_with("color:")) {
                    if (const auto parsed = parse_color_tag(tag.substr(6u))) {
                        active_color = *parsed;
                        pos = close + 1u;
                        continue;
                    }
                }
            }
        }
        const char ch = expanded[pos];
        if (ch == '\f' || (ch == '\n' && lines == 4)) {
            if (!buf.empty()) flush_page();
            ++pos;
            continue;
        }
        usize next = pos + 1u;
        while (next < expanded.size() && (static_cast<u8>(expanded[next]) & 0xc0u) == 0x80u) {
            ++next;
        }
        if (chars == chunk) {
            flush_page();
        }
        buf.append(expanded, pos, next - pos);
        if (ch == '\n') ++lines;
        ++chars;
        pos = next;
    }
    if (!buf.empty()) flush_page();
    if (pages.empty()) {
        pages.emplace_back();
        page_waits.emplace_back();
        page_colors.push_back(active_color);
    }
    current_page = 0u;
    revealed_chars = 0u;
    wait_ticks_remaining = 0u;
    next_wait_index = 0u;
    waiting_confirm = false;
    active = true;
}

void DialogueSession::step_typewriter(usize chars_per_tick) noexcept {
    if (!active || current_page >= pages.size()) return;
    const auto& page = pages[current_page];
    const bool instant_reveal = chars_per_tick >= page.size() && !page.empty();
    if (instant_reveal) {
        wait_ticks_remaining = 0u;
        if (current_page < page_waits.size()) next_wait_index = page_waits[current_page].size();
    }
    if (wait_ticks_remaining > 0u) {
        --wait_ticks_remaining;
        return;
    }
    usize remaining = std::max<usize>(chars_per_tick, 1u);
    while (revealed_chars < page.size() && remaining != 0) {
        if (!instant_reveal && current_page < page_waits.size()) {
            const auto& waits = page_waits[current_page];
            if (next_wait_index < waits.size() && waits[next_wait_index].byte_offset <= revealed_chars) {
                const u32 ticks = waits[next_wait_index].ticks;
                ++next_wait_index;
                if (ticks > 0u) {
                    wait_ticks_remaining = ticks - 1u;
                    return;
                }
            }
        }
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
        wait_ticks_remaining = 0u;
        next_wait_index = 0u;
        waiting_confirm = false;
        return true;
    }
    active = false;
    waiting_confirm = false;
    wait_ticks_remaining = 0u;
    return false;
}

StrView DialogueSession::current_page_text() const noexcept {
    if (!active || current_page >= pages.size()) return {};
    return pages[current_page];
}

Vec4 DialogueSession::current_page_color() const noexcept {
    if (!active || current_page >= page_colors.size()) return Vec4{1.0f};
    return page_colors[current_page];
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
    struct LocalePack {
        StrView code;
        std::array<StrView, 11> values;
    };
    static constexpr std::array<StrView, 11> kKeys{{
        "title.start",
        "title.continue",
        "title.options",
        "menu.items",
        "menu.equip",
        "menu.status",
        "menu.skills",
        "menu.save",
        "menu.config",
        "camp.rest",
        "world.map",
    }};
    static constexpr std::array<LocalePack, 13> kPacks{{
        {"en",
         {"New Game", "Continue", "Options", "Items", "Equip", "Status", "Skills", "Save", "Config", "Rest",
          "World Map"}},
        {"ja",
         {"\xE3\x81\xAF\xE3\x81\x98\xE3\x82\x81\xE3\x81\x8B\xE3\x82\x89",
          "\xE3\x81\xA4\xE3\x81\xA5\xE3\x81\x8D\xE3\x81\x8B\xE3\x82\x89",
          "\xE3\x82\xAA\xE3\x83\x97\xE3\x82\xB7\xE3\x83\xA7\xE3\x83\xB3",
          "\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0", "\xE3\x81\x9D\xE3\x81\x86\xE3\x81\xB3",
          "\xE3\x81\xA4\xE3\x82\x88\xE3\x81\x95", "\xE3\x82\xB9\xE3\x82\xAD\xE3\x83\xAB",
          "\xE3\x82\xBB\xE3\x83\xBC\xE3\x83\x96", "\xE3\x82\xB3\xE3\x83\xB3\xE3\x83\x95\xE3\x82\xA3\xE3\x82\xB0",
          "\xE3\x82\x84\xE3\x81\x99\xE3\x82\x80",
          "\xE3\x83\xAF\xE3\x83\xBC\xE3\x83\xAB\xE3\x83\x89\xE3\x83\x9E\xE3\x83\x83\xE3\x83\x97"}},
        {"ko",
         {"\xEC\xB2\x98\xEC\x9D\x8C\xEB\xB6\x80\xED\x84\xB0", "\xEC\x9D\xB4\xEC\x96\xB4\xED\x95\x98\xEA\xB8\xB0",
          "\xEC\x84\xA4\xEC\xA0\x95", "\xEC\x95\x84\xEC\x9D\xB4\xED\x85\x9C", "\xEC\x9E\xA5\xEB\xB9\x84",
          "\xEC\x83\x81\xED\x83\x9C", "\xEC\x8A\xA4\xED\x82\xAC", "\xEC\xA0\x80\xEC\x9E\xA5",
          "\xED\x99\x98\xEA\xB2\xBD\xEC\x84\xA4\xEC\xA0\x95", "\xED\x9C\xB4\xEC\x8B\x9D",
          "\xEC\x9B\x94\xEB\x93\x9C\xEB\xA7\xB5"}},
        {"zh_hans",
         {"\xE6\x96\xB0\xE6\xB8\xB8\xE6\x88\x8F", "\xE7\xBB\xA7\xE7\xBB\xAD", "\xE9\x80\x89\xE9\xA1\xB9",
          "\xE9\x81\x93\xE5\x85\xB7", "\xE8\xA3\x85\xE5\xA4\x87", "\xE7\x8A\xB6\xE6\x80\x81",
          "\xE6\x8A\x80\xE8\x83\xBD", "\xE5\xAD\x98\xE6\xA1\xA3", "\xE8\xAE\xBE\xE7\xBD\xAE",
          "\xE4\xBC\x91\xE6\x81\xAF", "\xE4\xB8\x96\xE7\x95\x8C\xE5\x9C\xB0\xE5\x9B\xBE"}},
        {"zh_hant",
         {"\xE6\x96\xB0\xE9\x81\x8A\xE6\x88\xB2", "\xE7\xB9\xBC\xE7\xBA\x8C", "\xE9\x81\xB8\xE9\xA0\x85",
          "\xE9\x81\x93\xE5\x85\xB7", "\xE8\xA3\x9D\xE5\x82\x99", "\xE7\x8B\x80\xE6\x85\x8B",
          "\xE6\x8A\x80\xE8\x83\xBD", "\xE5\xAD\x98\xE6\xAA\x94", "\xE8\xA8\xAD\xE5\xAE\x9A",
          "\xE4\xBC\x91\xE6\x81\xAF", "\xE4\xB8\x96\xE7\x95\x8C\xE5\x9C\xB0\xE5\x9C\x96"}},
        {"ar",
         {"\xD9\x84\xD8\xB9\xD8\xA8\xD8\xA9 \xD8\xAC\xD8\xAF\xD9\x8A\xD8\xAF\xD8\xA9",
          "\xD9\x85\xD8\xAA\xD8\xA7\xD8\xA8\xD8\xB9\xD8\xA9", "\xD8\xAE\xD9\x8A\xD8\xA7\xD8\xB1\xD8\xA7\xD8\xAA",
          "\xD8\xB9\xD9\x86\xD8\xA7\xD8\xB5\xD8\xB1", "\xD8\xB9\xD8\xAA\xD8\xA7\xD8\xAF",
          "\xD8\xA7\xD9\x84\xD8\xAD\xD8\xA7\xD9\x84\xD8\xA9", "\xD9\x85\xD9\x87\xD8\xA7\xD8\xB1\xD8\xA7\xD8\xAA",
          "\xD8\xAD\xD9\x81\xD8\xB8", "\xD8\xA5\xD8\xB9\xD8\xAF\xD8\xA7\xD8\xAF\xD8\xA7\xD8\xAA",
          "\xD8\xB1\xD8\xA7\xD8\xAD\xD8\xA9",
          "\xD8\xAE\xD8\xB1\xD9\x8A\xD8\xB7\xD8\xA9 \xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85"}},
        {"he",
         {"\xD7\x9E\xD7\xA9\xD7\x97\xD7\xA7 \xD7\x97\xD7\x93\xD7\xA9", "\xD7\x94\xD7\x9E\xD7\xA9\xD7\x9A",
          "\xD7\x90\xD7\xA4\xD7\xA9\xD7\xA8\xD7\x95\xD7\x99\xD7\x95\xD7\xAA",
          "\xD7\x97\xD7\xA4\xD7\xA6\xD7\x99\xD7\x9D", "\xD7\xA6\xD7\x99\xD7\x95\xD7\x93", "\xD7\x9E\xD7\xA6\xD7\x91",
          "\xD7\x9E\xD7\x99\xD7\x95\xD7\x9E\xD7\xA0\xD7\x95\xD7\x99\xD7\x95\xD7\xAA",
          "\xD7\xA9\xD7\x9E\xD7\x99\xD7\xA8\xD7\x94", "\xD7\x94\xD7\x92\xD7\x93\xD7\xA8\xD7\x95\xD7\xAA",
          "\xD7\x9E\xD7\xA0\xD7\x95\xD7\x97\xD7\x94",
          "\xD7\x9E\xD7\xA4\xD7\xAA \xD7\x94\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D"}},
        {"hi",
         {"\xE0\xA4\xA8\xE0\xA4\xAF\xE0\xA4\xBE \xE0\xA4\x96\xE0\xA5\x87\xE0\xA4\xB2",
          "\xE0\xA4\x9C\xE0\xA4\xBE\xE0\xA4\xB0\xE0\xA5\x80",
          "\xE0\xA4\xB5\xE0\xA4\xBF\xE0\xA4\x95\xE0\xA4\xB2\xE0\xA5\x8D\xE0\xA4\xAA",
          "\xE0\xA4\xB8\xE0\xA4\xBE\xE0\xA4\xAE\xE0\xA4\xBE\xE0\xA4\xA8", "\xE0\xA4\x95\xE0\xA4\xB5\xE0\xA4\x9A",
          "\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA5\xE0\xA4\xBF\xE0\xA4\xA4\xE0\xA4\xBF",
          "\xE0\xA4\x95\xE0\xA5\x8C\xE0\xA4\xB6\xE0\xA4\xB2",
          "\xE0\xA4\xB8\xE0\xA4\xB9\xE0\xA5\x87\xE0\xA4\x9C\xE0\xA5\x87\xE0\xA4\x82",
          "\xE0\xA4\xB8\xE0\xA5\x87\xE0\xA4\x9F\xE0\xA4\xBF\xE0\xA4\x82\xE0\xA4\x97",
          "\xE0\xA4\x86\xE0\xA4\xB0\xE0\xA4\xBE\xE0\xA4\xAE",
          "\xE0\xA4\xB5\xE0\xA4\xBF\xE0\xA4\xB6\xE0\xA5\x8D\xE0\xA4\xB5 "
          "\xE0\xA4\xA8\xE0\xA4\x95\xE0\xA5\x8D\xE0\xA4\xB6\xE0\xA4\xBE"}},
        {"th",
         {"\xE0\xB9\x80\xE0\xB8\xA3\xE0\xB8\xB4\xE0\xB9\x88\xE0\xB8\xA1\xE0\xB9\x80\xE0\xB8\x81\xE0\xB8\xA1",
          "\xE0\xB9\x80\xE0\xB8\xA5\xE0\xB9\x88\xE0\xB8\x99\xE0\xB8\x95\xE0\xB9\x88\xE0\xB8\xAD",
          "\xE0\xB8\x95\xE0\xB8\xB1\xE0\xB8\xA7\xE0\xB9\x80\xE0\xB8\xA5\xE0\xB8\xB7\xE0\xB8\xAD\xE0\xB8\x81",
          "\xE0\xB9\x84\xE0\xB8\xAD\xE0\xB9\x80\xE0\xB8\x97\xE0\xB8\xA1",
          "\xE0\xB8\xAD\xE0\xB8\xB8\xE0\xB8\x9B\xE0\xB8\x81\xE0\xB8\xA3\xE0\xB8\x93\xE0\xB9\x8C",
          "\xE0\xB8\xAA\xE0\xB8\x96\xE0\xB8\xB2\xE0\xB8\x99\xE0\xB8\xB0",
          "\xE0\xB8\x97\xE0\xB8\xB1\xE0\xB8\x81\xE0\xB8\xA9\xE0\xB8\xB0",
          "\xE0\xB8\x9A\xE0\xB8\xB1\xE0\xB8\x99\xE0\xB8\x97\xE0\xB8\xB6\xE0\xB8\x81",
          "\xE0\xB8\x95\xE0\xB8\xB1\xE0\xB9\x89\xE0\xB8\x87\xE0\xB8\x84\xE0\xB9\x88\xE0\xB8\xB2",
          "\xE0\xB8\x9E\xE0\xB8\xB1\xE0\xB8\x81\xE0\xB8\x9C\xE0\xB9\x88\xE0\xB8\xAD\xE0\xB8\x99",
          "\xE0\xB9\x81\xE0\xB8\x9C\xE0\xB8\x99\xE0\xB8\x97\xE0\xB8\xB5\xE0\xB9\x88\xE0\xB9\x82\xE0\xB8\xA5\xE0\xB8"
          "\x81"}},
        {"ru",
         {"\xD0\x9D\xD0\xBE\xD0\xB2\xD0\xB0\xD1\x8F \xD0\xB8\xD0\xB3\xD1\x80\xD0\xB0",
          "\xD0\x9F\xD1\x80\xD0\xBE\xD0\xB4\xD0\xBE\xD0\xBB\xD0\xB6\xD0\xB8\xD1\x82\xD1\x8C",
          "\xD0\x9D\xD0\xB0\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xB9\xD0\xBA\xD0\xB8",
          "\xD0\x9F\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82\xD1\x8B",
          "\xD0\xA1\xD0\xBD\xD0\xB0\xD1\x80\xD1\x8F\xD0\xB6\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5",
          "\xD0\xA1\xD1\x82\xD0\xB0\xD1\x82\xD1\x83\xD1\x81", "\xD0\x9D\xD0\xB0\xD0\xB2\xD1\x8B\xD0\xBA\xD0\xB8",
          "\xD0\xA1\xD0\xBE\xD1\x85\xD1\x80\xD0\xB0\xD0\xBD\xD0\xB8\xD1\x82\xD1\x8C",
          "\xD0\x9A\xD0\xBE\xD0\xBD\xD1\x84\xD0\xB8\xD0\xB3", "\xD0\x9E\xD1\x82\xD0\xB4\xD1\x8B\xD1\x85",
          "\xD0\x9A\xD0\xB0\xD1\x80\xD1\x82\xD0\xB0 \xD0\xBC\xD0\xB8\xD1\x80\xD0\xB0"}},
        {"el",
         {"\xCE\x9D\xCE\xAD\xCE\xBF \xCF\x80\xCE\xB1\xCE\xB9\xCF\x87\xCE\xBD\xCE\xAF\xCE\xB4\xCE\xB9",
          "\xCE\xA3\xCF\x85\xCE\xBD\xCE\xAD\xCF\x87\xCE\xB5\xCE\xB9\xCE\xB1",
          "\xCE\x95\xCF\x80\xCE\xB9\xCE\xBB\xCE\xBF\xCE\xB3\xCE\xAD\xCF\x82",
          "\xCE\x91\xCE\xBD\xCF\x84\xCE\xB9\xCE\xBA\xCE\xB5\xCE\xAF\xCE\xBC\xCE\xB5\xCE\xBD\xCE\xB1",
          "\xCE\x95\xCE\xBE\xCE\xBF\xCF\x80\xCE\xBB\xCE\xB9\xCF\x83\xCE\xBC\xCF\x8C\xCF\x82",
          "\xCE\x9A\xCE\xB1\xCF\x84\xCE\xAC\xCF\x83\xCF\x84\xCE\xB1\xCF\x83\xCE\xB7",
          "\xCE\x94\xCE\xB5\xCE\xBE\xCE\xB9\xCF\x8C\xCF\x84\xCE\xB7\xCF\x84\xCE\xB5\xCF\x82",
          "\xCE\x91\xCF\x80\xCE\xBF\xCE\xB8\xCE\xAE\xCE\xBA\xCE\xB5\xCF\x85\xCF\x83\xCE\xB7",
          "\xCE\xA1\xCF\x85\xCE\xB8\xCE\xBC\xCE\xAF\xCF\x83\xCE\xB5\xCE\xB9\xCF\x82",
          "\xCE\x9E\xCE\xB5\xCE\xBA\xCE\xBF\xCF\x8D\xCF\x81\xCE\xB1\xCF\x83\xCE\xB7",
          "\xCE\xA0\xCE\xB1\xCE\xB3\xCE\xBA\xCF\x8C\xCF\x83\xCE\xBC\xCE\xB9\xCE\xBF\xCF\x82 "
          "\xCF\x87\xCE\xAC\xCF\x81\xCF\x84\xCE\xB7\xCF\x82"}},
        {"vi",
         {"Tr\xC3\xB2 ch\xC6\xA1i m\xE1\xBB\x9Bi",
          "Ti\xE1\xBA\xBFp t\xE1\xBB\xA5"
          "c",
          "T\xC3\xB9y ch\xE1\xBB\x8Dn", "V\xE1\xBA\xADt ph\xE1\xBA\xA9m", "Trang b\xE1\xBB\x8B",
          "Tr\xE1\xBA\xA1ng th\xC3\xA1i", "K\xE1\xBB\xB9 n\xC4\x83ng", "L\xC6\xB0u", "C\xE1\xBA\xA5u h\xC3\xACnh",
          "Ngh\xE1\xBB\x89 ng\xC6\xA1i", "B\xE1\xBA\xA3n \xC4\x91\xE1\xBB\x93"}},
        {"de",
         {"Neues Spiel", "Fortsetzen", "Optionen", "Gegenst\xC3\xA4nde", "Ausr\xC3\xBCstung", "Status",
          "F\xC3\xA4higkeiten", "Speichern", "Konfiguration", "Ausruhen", "Weltkarte"}},
    }};
    for (const auto& pack : kPacks) {
        for (usize i = 0; i < kKeys.size(); ++i) {
            set_entry(pack.code, kKeys[i], pack.values[i]);
        }
    }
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
                                       ctx.zenny, 120u, ctx.script_vars);
                    yielded = true;
                }
                break;
            case ScenarioOpKind::ShowChoice:
                if (ctx.choice != nullptr) {
                    auto choices = op.choices;
                    for (auto& choice : choices)
                        choice = substitute_vars(choice, ctx.hero_name, ctx.zenny, ctx.script_vars);
                    ctx.choice->open(std::move(choices));
                    yielded = true;
                }
                break;
            case ScenarioOpKind::MoveActor:
                if (ctx.on_move_actor) {
                    ctx.on_move_actor(op.key, op.vec);
                } else if (ctx.world != nullptr) {
                    auto view = ctx.world->registry().view<engine::sim::Name, engine::sim::Transform>();
                    for (const entt::entity e : view) {
                        if (view.get<engine::sim::Name>(e).id == op.key) {
                            view.get<engine::sim::Transform>(e).position = op.vec;
                            break;
                        }
                    }
                }
                break;
            case ScenarioOpKind::FaceActor:
                if (ctx.on_face_actor) {
                    ctx.on_face_actor(op.key, op.vec);
                } else if (ctx.world != nullptr) {
                    auto view = ctx.world->registry().view<engine::sim::Name, ActorLocomotion>();
                    for (const entt::entity e : view) {
                        if (view.get<engine::sim::Name>(e).id == op.key) {
                            auto& loc = view.get<ActorLocomotion>(e);
                            loc.yaw_rad = std::atan2(op.vec.x, op.vec.z);
                            loc.facing_override = true;
                            break;
                        }
                    }
                }
                break;
            case ScenarioOpKind::SpawnActor:
                ctx.spawned_actors.push_back(op.text);
                if (ctx.on_spawn_actor) {
                    ctx.on_spawn_actor(op.text, op.vec);
                } else if (ctx.world != nullptr) {
                    (void)spawn_field_actor(*ctx.world, op.text, op.vec, ActorLocomotion{});
                }
                break;
            case ScenarioOpKind::PlaySound:
                ctx.played_sounds.push_back(op.key);
                if (ctx.on_play_sound) ctx.on_play_sound(op.key, op.vec);
                break;
            case ScenarioOpKind::TintScreen: {
                const f32 target_alpha = std::clamp(static_cast<f32>(op.arg_i32) / 100.0f, 0.0f, 1.0f);
                const Vec4 tint{op.vec.x, op.vec.y, op.vec.z, target_alpha};
                if (ctx.fade != nullptr) ctx.fade->fade_to(target_alpha);
                if (ctx.screen_effect != nullptr) ctx.screen_effect->set_tint(tint);
                if (ctx.on_tint_screen) ctx.on_tint_screen(tint, target_alpha);
                break;
            }
            case ScenarioOpKind::WarpArea:
                if (ctx.area != nullptr) {
                    ctx.area->area_id = op.text;
                    ctx.area->player_pos = op.vec;
                }
                if (ctx.on_warp_area) ctx.on_warp_area(op.text, op.vec);
                break;
            case ScenarioOpKind::AdvanceChapter: {
                const u32 next_ch = static_cast<u32>(std::max(op.arg_i32, 0));
                if (ctx.progress != nullptr) {
                    ctx.progress->mark_completed(ctx.progress->active_scenario_id);
                    ctx.progress->chapter_index = next_ch;
                    ctx.progress->active_scenario_id = op.text;
                }
                if (ctx.on_advance_chapter) ctx.on_advance_chapter(next_ch, op.text);
                break;
            }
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
