#include <foundation/base/types.hpp>
#include <foundation/host/directory_mount.hpp>
#include <foundation/host/files.hpp>
#include <foundation/host/writable_directory.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
  #include <csignal>
  #include <sys/resource.h>
  #include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace foundation;
using namespace foundation::types;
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
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

bool lists(const std::expected<std::vector<io::dir_entry>, vfs_error>& actual,
           const std::vector<io::dir_entry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

usize entries_on_disk(const fs::path& directory) {
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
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
#if defined(_WIN32)
    std::ofstream(root / "user/data/saves/slot2.sav.TMP-1-2-3") << "partial";
#else
    std::ofstream(root / "user/data/saves/slot2.sav:tmp:1:1") << "partial";
#endif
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

void test_unicode_names(const fs::path& root) {
    auto saves = host::writable_directory::open_root(root);
    REQUIRE(saves);
    auto& store = **saves;
    io::vfs table;
    table.add(*saves);

    const std::string virtual_path = "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.SAV";
    const fs::path disk_path =
        root / fs::path(u8"saves") / fs::path(u8"caf\u00e9") / fs::path(u8"\u65e5\u672c\u8a9e.sav");
    CHECK(store.replace(virtual_path, bytes("first")).has_value());
    CHECK(store.replace(virtual_path, bytes("second")).has_value());
    CHECK(disk(disk_path) == "second");
    CHECK(read_all(table, "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav") == "second");
    const auto listed = store.list("saves/caf\xc3\xa9");
    CHECK((listed && listed->size() == 1 && listed->front().name == "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav" &&
           !listed->front().directory));
    CHECK(store.remove(virtual_path).has_value());
    CHECK(!fs::exists(disk_path));
#if defined(_WIN32)
    CHECK(store.replace(std::string_view("\xff", 1), bytes("x")) == std::unexpected(vfs_error::denied));
#endif
}

void test_failures_keep_old_file(const fs::path& root) {
    auto saves = host::writable_directory::open_root(root, {.max_file_size = 16});
    REQUIRE(saves);
    auto& store = **saves;
    CHECK(store.replace("slot.sav", bytes("old")).has_value());

    CHECK(store.replace("slot.sav", bytes("seventeen bytes!!")) == std::unexpected(vfs_error::too_large));
    CHECK(disk(root / "slot.sav") == "old");

#if !defined(_WIN32)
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
#endif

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
    std::error_code error;
    fs::create_symlink(root / "outside/secret", root / "store/link", error);
#if defined(_WIN32)
    if (error) return; // Link creation needs SeCreateSymbolicLinkPrivilege or Developer Mode.
#else
    REQUIRE_FALSE(error);
#endif
    fs::create_directory_symlink(root / "outside", root / "store/dirlink", error);
#if defined(_WIN32)
    if (error) return;
#else
    REQUIRE_FALSE(error);
#endif

    CHECK(store.stat("link") == std::unexpected(vfs_error::denied));
    CHECK(store.stat("link/below") == std::unexpected(vfs_error::denied));
    CHECK(store.open("dirlink/secret") == std::unexpected(vfs_error::denied));
    CHECK(store.replace("dirlink/new", bytes("planted")) == std::unexpected(vfs_error::denied));
    CHECK(!fs::exists(root / "outside/new"));
    const auto listed = store.list("");
    CHECK((listed && listed->empty()));

    // Replacing a link swaps the link itself for a regular file; the target is untouched.
    CHECK(store.replace("link", bytes("mine")).has_value());
    CHECK(disk(root / "outside/secret") == "secret");
    CHECK(disk(root / "store/link") == "mine");
    CHECK(!fs::is_symlink(root / "store/link"));
    const fs::path linked_root = root / "linked-store";
    fs::create_directory_symlink(root / "outside", linked_root);
    CHECK(host::writable_directory::open_root(linked_root) == std::unexpected(vfs_error::denied));
}
} // namespace

// A regular file over a lower directory hides it in host mounts exactly as in memory mounts.
void test_file_hides_lower(const fs::path& root) {
    auto made = host::writable_directory::open_root(root);
    REQUIRE(made);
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
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    test_overlay_and_replace(root / "overlay");
    test_unicode_names(root / "unicode");
    test_failures_keep_old_file(root / "failures");
    test_links_are_refused(root / "links");
    test_file_hides_lower(root / "hides");
}

TEST_CASE("foundation_host_files") {
    using namespace foundation::host;
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    auto path = root / "slots" / "manual";
    replace_file(path, "old");
    replace_file(path, "new data");
    CHECK(read_file(path, 8) == "new data");
    CHECK_THROWS_AS(read_file(path, 7), std::runtime_error);
    CHECK_THROWS_AS(read_file(root / "missing", 8), std::runtime_error);

    std::error_code error;
    fs::create_symlink(path, root / "link", error);
#if !defined(_WIN32)
    REQUIRE_FALSE(error);
    CHECK_THROWS_AS(read_file(root / "link", 8), std::runtime_error);
#else
    if (!error) CHECK_THROWS_AS(read_file(root / "link", 8), std::runtime_error);
#endif
    CHECK_THROWS_AS(replace_file(root / "slots", "invalid"), std::runtime_error);
    CHECK(read_file(path, 8) == "new data");
}
