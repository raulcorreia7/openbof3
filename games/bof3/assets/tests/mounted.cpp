#include <bof3/assets/formats/mounted.hpp>
#include <bof3/assets/formats/texture.hpp>

#include "corpus.hpp"

#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace io;
using namespace corpus;

TEST_CASE("bof3_retail_mounted") {
    Vfs files;
    auto base = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {12}}});
    auto edit = EncodeTim({TimMode::Direct15, {}, {0, 0, 1, 1, {34}}});
    files.Add(MakeMemoryMount({{"image.TIM", base}}).value());
    auto snapshot = files;
    auto overlay = files.Add(MakeMemoryMount({{"IMAGE.TIM;1", edit}}).value());
    const auto& format = FindFormat("tim");
    auto image = DecodeAsset(files, "image.tim", edit.size(), format);
    REQUIRE_MESSAGE((image && format.encode(*image) == edit), "overlay priority");
    REQUIRE_MESSAGE(ReadAsset(snapshot, "image.tim", base.size()).value() == base, "snapshot");
    auto short_budget = ReadAsset(files, "image.tim", edit.size() - 1);
    REQUIRE_MESSAGE((!short_budget && short_budget.error() == VfsError::TooLarge), "limit ignored");
    auto missing = DecodeAsset(files, "absent", 32, format);
    REQUIRE_MESSAGE((!missing && missing.error() == VfsError::NotFound), "lost mount error");
    REQUIRE_MESSAGE(files.Remove(overlay), "remove");
    REQUIRE_MESSAGE(format.encode(*image) == edit, "borrowed a removed overlay");
    REQUIRE_MESSAGE(format.encode(DecodeAsset(files, "image.tim", 100, format).value()) == base, "restore");
    files.Add(MakeMemoryMount({{"image.tim", {std::byte{1}}}}).value());
    Reject([&] {
        const auto decoded = DecodeAsset(files, "image.tim", 100, format);
        (void)decoded;
    });
}
