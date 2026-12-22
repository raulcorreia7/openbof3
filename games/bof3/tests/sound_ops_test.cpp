#include <bof3/sound_ops.hpp>

#include <doctest/doctest.h>

namespace {

int g_spu_quit_calls = 0;

void fake_spu_quit() {
    ++g_spu_quit_calls;
}

} // namespace

TEST_CASE("sound_ops::quit_spu invokes callback once") {
    g_spu_quit_calls = 0;
    bof3::sound_ops::quit_spu(&fake_spu_quit);
    CHECK(g_spu_quit_calls == 1);
}
