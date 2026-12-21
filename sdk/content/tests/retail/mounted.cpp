#include <content/retail/mounted.hpp>
#include <content/retail/texture.hpp>

#include "../corpus.hpp"

#include <doctest/doctest.h>

using namespace content::retail;
using namespace foundation::io;
using namespace corpus;

TEST_CASE("sdk_content_retail_mounted") {
    vfs files;
    auto base = encode_tim({TimMode::direct15, {}, {0, 0, 1, 1, {12}}});
    auto edit = encode_tim({TimMode::direct15, {}, {0, 0, 1, 1, {34}}});
    files.add(make_memory_mount({{"image.TIM", base}}).value());
    auto snapshot = files;
    auto overlay = files.add(make_memory_mount({{"IMAGE.TIM;1", edit}}).value());
    const auto& format = find_format("tim");
    auto image = decode_asset(files, "image.tim", edit.size(), format);
    REQUIRE_MESSAGE((image && format.encode(*image) == edit), "overlay priority");
    REQUIRE_MESSAGE(read_asset(snapshot, "image.tim", base.size()).value() == base, "snapshot");
    auto short_budget = read_asset(files, "image.tim", edit.size() - 1);
    REQUIRE_MESSAGE((!short_budget && short_budget.error() == vfs_error::too_large), "limit ignored");
    auto missing = decode_asset(files, "absent", 32, format);
    REQUIRE_MESSAGE((!missing && missing.error() == vfs_error::not_found), "lost mount error");
    REQUIRE_MESSAGE(files.remove(overlay), "remove");
    REQUIRE_MESSAGE(format.encode(*image) == edit, "borrowed a removed overlay");
    REQUIRE_MESSAGE(format.encode(decode_asset(files, "image.tim", 100, format).value()) == base, "restore");
    files.add(make_memory_mount({{"image.tim", {std::byte{1}}}}).value());
    reject([&] {
        const auto decoded = decode_asset(files, "image.tim", 100, format);
        (void)decoded;
    });
}
