#include "ui/play.hpp"
#include "ui/scene.hpp"
#include <foundation/host/files.hpp>
#include <engine/fixed_step_clock.hpp>
#include <algorithm>
#include <chrono>
#include <optional>
#include <thread>

namespace reborn::ui {
namespace {
using engine::Canvas;
using engine::Key;
using content::data::Campaign;
using std::to_string;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
constexpr auto ink = 0x10111bU;
constexpr auto paper = 0xfcf5e9U;
constexpr auto muted = 0xb9b8cbU;

void meter(Canvas& c, int x, std::string_view name, int hp, int maximum, unsigned accent) {
    c.text(x, 36, 16, muted, name);
    c.text(x, 59, 20, paper, to_string(hp) + " / " + to_string(maximum));
    c.rect(x, 96, 182, 6, 0x353544);
    c.rect(x, 96, 182 * hp / maximum, 6, accent);
}

std::string controls(const State& s, const Campaign& game) {
    switch (s.phase) {
    case Phase::Field:
        if (s.x == 3) return "ENTER   Shop     /     Right   Continue";
        if (s.x == 9) return "ENTER   Start battle";
        return "Left / Right   Walk      1   To shop      2   To encounter";
    case Phase::Shop: return "1   Buy " + game.item + "      2   Leave";
    case Phase::Battle:
        return "1   Strike      2   " + (s.charge == 2 ? game.ability : std::string("Brace & charge")) +
               "      3   Heal";
    case Phase::Choice: return "1 / 2   Decide";
    case Phase::Result: return "ENTER   Continue";
    case Phase::Ending: return "ENTER   New journey";
    case Phase::Defeat: return "Down   Retry encounter      ENTER   Start over";
    }
    return {};
}

void render(Canvas& c, const Campaign& game, const State& s, unsigned frame, bool detail,
            const std::string& notification) {
    const auto& chapter = game.chapters.at(s.chapter);
    const auto accent = game.palette[3];
    c.clear(ink);
    c.rect(48, 37, 5, 65, accent);
    c.text(70, 28, 17, accent, game.title + "    /    " + to_string(s.chapter + 1) + " of " + to_string(game.chapters.size()));
    c.text(68, 51, 35, paper, chapter.place);
    meter(c, 573, game.hero, s.hp, game.max_hp, accent);
    if (s.phase == Phase::Battle) {
        meter(c, 821, chapter.foe, s.enemy_hp, chapter.hp, 0xf58a6a);
        c.text(1060, 36, 16, muted, "CHARGE");
        c.text(1060, 59, 23, paper, to_string(s.charge) + " / 2");
    } else {
        c.text(832, 36, 16, muted, "COINS");
        c.text(832, 59, 25, paper, to_string(s.coins));
        c.text(989, 36, 16, muted, game.item);
        c.text(989, 59, 25, paper, to_string(s.tonics));
    }
    draw_scene(c, game, s, frame, detail);
    const auto label = [&]() -> std::string {
        switch (s.phase) {
        case Phase::Field: return s.x == 3 ? "SHOP" : s.x == 9 ? chapter.foe : "EXPLORE";
        case Phase::Battle: return "TURN " + to_string(s.turn + 1) + "    /    Next hit  " + to_string(chapter.power) + " HP    /    Heals left  " + to_string(s.tonics);
        case Phase::Choice: return "CHOOSE YOUR PATH";
        case Phase::Result: return "AFTERMATH";
        case Phase::Ending: return "THE END";
        case Phase::Shop: return "SHOP    /    " + to_string(chapter.price) + " coins per tonic";
        case Phase::Defeat: return "DEFEAT";
        }
        return {};
    }();
    c.text(48, 482, 16, accent, label);
    if (s.phase == Phase::Choice) {
        c.text(48, 519, 21, paper, "1     " + chapter.choice_a);
        c.text(48, 556, 21, paper, "2     " + chapter.choice_b);
    } else {
        c.text(48, 512, s.message.size() > 185 ? 19 : 21, paper, s.message, 1170);
    }
    c.rect(48, 629, 1184, 1, 0x41414d);
    c.text(48, 650, 17, accent, notification.empty() ? controls(s, game) : notification, 710);
    c.text(791, 650, 16, muted, "F5   Save      F9   Load      H   Detail      Esc   Exit");
}

bool input(const Campaign& game, State& state, Key key) {
    if (state.phase == Phase::Field && (key == Key::One || key == Key::Two)) {
        const int destination = key == Key::One ? 3 : 9;
        while (state.x != destination)
            step(game, state, state.x < destination ? Action::Right : Action::Left);
        return true;
    }
    switch (key) {
    case Key::Left: step(game, state, Action::Left); break;
    case Key::Right: step(game, state, Action::Right); break;
    case Key::Enter: step(game, state, Action::Interact); break;
    case Key::One: step(game, state, Action::Primary); break;
    case Key::Two: step(game, state, Action::Secondary); break;
    case Key::Three: step(game, state, Action::Tonic); break;
    default: return false;
    }
    return true;
}
}

void play(const Campaign& game, const fs::path& save_dir, const fs::path& screenshot, bool reduced_motion) {
    using namespace foundation::host;
    using Clock = std::chrono::steady_clock;
    Canvas canvas(game.title);
    auto state = start(game);
    const auto slot = save_dir / (game.id + ".sav");
    const auto checkpoint = save_dir / (game.id + ".auto");
    bool detail = true;
    std::string notice;
    auto expires = Clock::now();
    if (screenshot.empty() && fs::exists(checkpoint)) {
        notice = "Down   Resume last encounter     /     Right   Start fresh";
        expires += 10s;
    }
    engine::FixedStepClock clock(16666667ns);
    auto last = Clock::now();
    unsigned frame = 0;
    for (;;) {
        const auto now = Clock::now();
        if (now >= expires) notice.clear();
        frame += static_cast<unsigned>(clock.advance(now - last));
        last = now;
        const Key key = canvas.poll();
        if (key == Key::Quit || key == Key::Escape) break;
        try {
            if (key != Key::None) {
                expires = now + 2400ms;
                notice.clear();
            }
            if (key == Key::Save) {
                replace_file(slot, save(game, state));
                notice = "Saved";
            } else if (key == Key::Load || key == Key::Down) {
                state = load(game, read_file(key == Key::Load ? slot : checkpoint, 1024));
                notice = "Restored";
            } else if (key == Key::Style) {
                detail = !detail;
            } else {
                const auto before = state.phase;
                if (input(game, state, key)) {
                    canvas.tone(before == Phase::Battle ? 280 : 520, 48);
                    if (before == Phase::Field && state.phase == Phase::Battle)
                        replace_file(checkpoint, save(game, state));
                }
            }
        } catch (const std::exception& error) {
            notice = "Save or load failed. " + std::string(error.what()).substr(0, 80);
        }
        render(canvas, game, state, reduced_motion ? 0 : frame, detail, notice);
        if (!screenshot.empty()) {
            canvas.screenshot(screenshot.c_str());
            return;
        }
        canvas.present();
        std::this_thread::sleep_until(now + 16ms);
    }
}
}
