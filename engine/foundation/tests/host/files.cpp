#include <doctest/doctest.h>
#include <foundation/host/files.hpp>

#include <stdexcept>
#include <unistd.h>

TEST_CASE("foundation_host_files") {
    namespace fs = std::filesystem;
    using namespace foundation::host;
    const auto root = fs::temp_directory_path() / ("host-files-" + std::to_string(::getpid()));
    REQUIRE(fs::create_directory(root));
    auto path = root / "slots" / "manual";
    replace_file(path, "old");
    replace_file(path, "new data");
    CHECK(read_file(path, 8) == "new data");
    CHECK_THROWS_AS(read_file(path, 7), std::runtime_error);
    fs::create_symlink(path, root / "link");
    CHECK_THROWS_AS(read_file(root / "link", 8), std::runtime_error);
    CHECK_THROWS_AS(replace_file(root / "slots", "invalid"), std::runtime_error);
    CHECK(read_file(path, 8) == "new data");
    fs::remove_all(root);
}
