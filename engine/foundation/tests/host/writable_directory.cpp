#include <foundation/host/directory_mount.hpp>
#include <foundation/host/files.hpp>
#include <foundation/host/writable_directory.hpp>

#include <csignal>
#include <doctest/doctest.h>
#include <fstream>
#include <stdexcept>
#include <string>
#include <sys/resource.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using namespace foundation;
using io::vfs_error;

std::span<const std::byte> bytes(std::string_view text) {
    return std::as_bytes(std::span(text));
}

std::string disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string read_all(const io::vfs& table, std::string_view path) {
    auto source = table.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<std::size_t>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

bool lists(const std::expected<std::vector<io::dir_entry>, vfs_error>& actual,
           const std::vector<io::dir_entry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

std::size_t entries_on_disk(const fs::path& directory) {
    return static_cast<std::size_t>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void test_overlay_and_replace(const fs::path& root) {
    fs::create_directories(root / "defaults/saves");
    std::ofstream(root / "defaults/saves/slot1.sav") << "default";
    auto defaults = host::make_directory_mount(root / "defaults");
    auto saves = host::writable_directory::open_root(root / "user/data");
    CHECK((defaults.has_value() && saves.has_value()));
    if (!defaults || !saves) return;
    auto& store = **saves;

    io::vfs table;
    table.add(*defaults);
    table.add(*saves);
    CHECK(read_all(table, "saves/slot1.sav") == "default");

    CHECK(store.replace("Saves/Slot1.SAV;1", bytes("first")).has_value());
    CHECK(disk(root / "user/data/saves/slot1.sav") == "first");
    CHECK(read_all(table, "SAVES/SLOT1.SAV") == "first");
    CHECK(store.replace("saves/slot1.sav", bytes("second, longer")).has_value());
    CHECK(read_all(table, "saves/slot1.sav") == "second, longer");
    CHECK(table.stat("saves")->directory);

    std::ofstream(root / "user/data/saves/Foreign.TXT") << "x";
    std::ofstream(root / "user/data/saves/slot2.sav:tmp:1:1") << "partial";
    const auto listed = store.list("saves");
    const std::vector<io::dir_entry> canonical_only{{"slot1.sav", false}};
    CHECK((listed && *listed == canonical_only));

    for (int pass = 0; pass < 3; ++pass) CHECK(lists(store.list(""), {{"saves", true}}));

    CHECK(store.remove("saves/slot1.sav").has_value());
    CHECK(store.remove("saves/slot1.sav") == std::unexpected(vfs_error::not_found));
    CHECK(read_all(table, "saves/slot1.sav") == "default");
    CHECK(store.remove("saves") == std::unexpected(vfs_error::denied));
    CHECK(store.replace("../escape", bytes("x")) == std::unexpected(vfs_error::invalid_path));
}

void test_failures_keep_old_file(const fs::path& root) {
    auto saves = host::writable_directory::open_root(root, {.max_file_size = 16});
    REQUIRE(saves);
    auto& store = **saves;
    CHECK(store.replace("slot.sav", bytes("old")).has_value());

    CHECK(store.replace("slot.sav", bytes("seventeen bytes!!")) == std::unexpected(vfs_error::too_large));
    CHECK(disk(root / "slot.sav") == "old");

    // A write that fails part way, here at the file size limit, leaves no temporary and the old file.
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit original{};
    ::getrlimit(RLIMIT_FSIZE, &original);
    rlimit tight = original;
    tight.rlim_cur = 4;
    ::setrlimit(RLIMIT_FSIZE, &tight);
    const auto partial = store.replace("slot.sav", bytes("twelve bytes"));
    ::setrlimit(RLIMIT_FSIZE, &original);
    CHECK(partial == std::unexpected(vfs_error::io));
    CHECK(disk(root / "slot.sav") == "old");
    CHECK(entries_on_disk(root) == 1);

    fs::create_directory(root / "dir");
    CHECK(store.replace("dir", bytes("x")) == std::unexpected(vfs_error::denied));
    CHECK(entries_on_disk(root) == 2);
}

void test_links_are_refused(const fs::path& root) {
    fs::create_directories(root / "outside");
    std::ofstream(root / "outside/secret") << "secret";
    auto saves = host::writable_directory::open_root(root / "store");
    REQUIRE(saves);
    auto& store = **saves;
    fs::create_symlink(root / "outside/secret", root / "store/link");
    fs::create_directory_symlink(root / "outside", root / "store/dirlink");

    CHECK(store.stat("link") == std::unexpected(vfs_error::denied));
    CHECK(store.stat("link/below") == std::unexpected(vfs_error::denied));
    CHECK(store.open("dirlink/secret") == std::unexpected(vfs_error::denied));
    CHECK(store.replace("dirlink/new", bytes("planted")) == std::unexpected(vfs_error::denied));
    CHECK(!fs::exists(root / "outside/new"));
    const auto listed = store.list("");
    CHECK((listed && listed->empty()));

    // Replacing a link swaps the link itself for a regular file; the target is untouched.
    CHECK(store.replace("link", bytes("mine")).has_value());
    CHECK((disk(root / "outside/secret") == "secret" && disk(root / "store/link") == "mine"));
    CHECK(!fs::is_symlink(root / "store/link"));
}
} // namespace

// A regular file over a lower directory hides it in host mounts exactly as in memory mounts.
void test_file_hides_lower(const fs::path& root) {
    auto made = host::writable_directory::open_root(root);
    if (!made) return;
    const std::shared_ptr<host::writable_directory> store = std::move(*made);
    CHECK(store->replace("a", bytes("f")).has_value());
    CHECK(store->stat("a/x") == std::unexpected(vfs_error::not_found));
    CHECK(store->replace("a/y", bytes("y")) == std::unexpected(vfs_error::denied)); // cannot write under a file
    const auto directory = host::make_directory_mount(root);
    CHECK((directory && (*directory)->stat("a/x") == std::unexpected(vfs_error::not_found)));

    io::vfs table;
    const auto lower = table.add(*io::make_memory_mount({{"a/x", {std::byte{1}}}}), 0);
    table.add(store, 1);
    CHECK(table.resolve("a/x") == std::unexpected(vfs_error::not_found));
    const auto report = table.overlaps();
    const std::vector<io::vfs::overlap> wanted{{"a/x", {lower}, std::unexpected(vfs_error::not_found)}};
    CHECK((report && *report == wanted));
}

TEST_CASE("foundation_host_writable_directory") {

    const auto root = fs::temp_directory_path() / ("writable-directory-" + std::to_string(::getpid()));
    fs::remove_all(root);
    test_overlay_and_replace(root / "overlay");
    test_failures_keep_old_file(root / "failures");
    test_links_are_refused(root / "links");
    test_file_hides_lower(root / "hides");
    fs::remove_all(root);
}

TEST_CASE("foundation_host_files") {
    using namespace foundation::host;
    const auto root = fs::temp_directory_path() / ("host-files-" + std::to_string(::getpid()));
    fs::remove_all(root);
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
