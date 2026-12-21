#include <content/retail/animation.hpp>
#include <content/retail/registry.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <doctest/doctest.h>

using namespace corpus;
using namespace content::retail;
using std::byte;

TEST_CASE("sdk_content_retail_animation") {
    std::vector bytes{byte{1}, byte{2},    byte{},     byte{},  byte{128}, byte{1}, byte{2},   byte{},
                      byte{1}, byte{0x81}, byte{0xfd}, byte{4}, byte{7},   byte{9}, byte{0xaa}};
    const auto& format = find_format("animation");
    auto stream = format.decode({bytes});
    const auto& clip = std::any_cast<const AnimationStream&>(stream).clip;
    REQUIRE_MESSAGE((clip.steps.at(1).target == 1 && clip.frames.at(0).at(0).x == -3), "animation fields");
    REQUIRE_MESSAGE(format.encode(stream) == bytes, "animation padding");
    for (foundation::scalars::i32 pos : {0, 1, 3, 5, 6, 8}) {
        auto bad = bytes;
        bad[pos] = byte{255};
        reject([&] { parse_animation(bad); });
    }
    auto invalid = clip;
    invalid.steps[0].target = 1;
    reject([&] { encode_animation({invalid}); });
}
