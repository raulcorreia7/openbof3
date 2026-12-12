#include "presentation/meadow.hpp"
#include "ui/play.hpp"
#include "ui/scene.hpp"

static_assert(&reborn::play == &reborn::ui::play);
static_assert(&reborn::draw_scene == &reborn::ui::draw_scene);
static_assert(&reborn::field::compose == &reborn::presentation::compose);

int main() {}
