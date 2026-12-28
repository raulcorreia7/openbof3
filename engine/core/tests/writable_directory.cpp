#include <engine/core/fs/directory_mount.hpp>
#include <engine/core/fs/files.hpp>
#include <engine/core/fs/writable_directory.hpp>
#include <engine/core/types.hpp>

#include "../fs/backend.hpp"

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
using namespace core;
using io::VfsError;

std::span<const std::byte> Bytes(std::string_view text) {
    return std::as_bytes(std::span(text));
}

std::string Disk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string ReadAll(const io::Vfs& table, std::string_view path) {
    auto source = table.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

bool Lists(const std::expected<std::vector<io::DirEntry>, VfsError>& actual, const std::vector<io::DirEntry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

usize EntriesOnDisk(const fs::path& directory) {
    return static_cast<usize>(std::distance(fs::directory_iterator(directory), fs::directory_iterator()));
}

void TestOverlayAndReplace(const fs::path& root) {
    fs::create_directories(root / "defaults/saves");
    std::ofstream(root / "defaults/saves/slot1.sav") << "default";
    auto defaults = platform::MakeDirectoryMount(root / "defaults");
    auto saves = platform::WritableDirectory::OpenRoot(root / "user/data");
    CHECK((defaults.has_value() && saves.has_value()));
    if (!defaults || !saves) return;
    auto& store = **saves;

    io::Vfs table;
    table.Add(*defaults);
    table.Add(*saves);
    CHECK(ReadAll(table, "saves/slot1.sav") == "default");

    CHECK(store.Replace("Saves/Slot1.SAV;1", Bytes("first")).has_value());
    CHECK(Disk(root / "user/data/saves/slot1.sav") == "first");
    CHECK(ReadAll(table, "SAVES/SLOT1.SAV") == "first");
    CHECK(store.Replace("saves/slot1.sav", Bytes("second, longer")).has_value());
    CHECK(ReadAll(table, "saves/slot1.sav") == "second, longer");
    CHECK(table.Stat("saves")->directory);

    std::ofstream(root / "user/data/saves/Foreign.TXT") << "x";
#if defined(_WIN32)
    std::ofstream(root / "user/data/saves/slot2.sav.TMP-1-2-3") << "partial";
#else
    std::ofstream(root / "user/data/saves/slot2.sav:tmp:1:1") << "partial";
#endif
    const auto listed = store.List("saves");
    const std::vector<io::DirEntry> canonical_only{{"slot1.sav", false}};
    CHECK((listed && *listed == canonical_only));

    for (int pass = 0; pass < 3; ++pass) CHECK(Lists(store.List(""), {{"saves", true}}));

    CHECK(store.Remove("saves/slot1.sav").has_value());
    CHECK(store.Remove("saves/slot1.sav") == std::unexpected(VfsError::NotFound));
    CHECK(ReadAll(table, "saves/slot1.sav") == "default");
    CHECK(store.Remove("saves") == std::unexpected(VfsError::Denied));
    CHECK(store.Replace("../escape", Bytes("x")) == std::unexpected(VfsError::InvalidPath));
}

void TestUnicodeNames(const fs::path& root) {
    auto saves = platform::WritableDirectory::OpenRoot(root);
    REQUIRE(saves);
    auto& store = **saves;
    io::Vfs table;
    table.Add(*saves);

    const std::string virtual_path = "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.SAV";
    const fs::path disk_path =
        root / fs::path(u8"saves") / fs::path(u8"caf\u00e9") / fs::path(u8"\u65e5\u672c\u8a9e.sav");
    CHECK(store.Replace(virtual_path, Bytes("first")).has_value());
    CHECK(store.Replace(virtual_path, Bytes("second")).has_value());
    CHECK(Disk(disk_path) == "second");
    CHECK(ReadAll(table, "saves/caf\xc3\xa9/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav") == "second");
    const auto listed = store.List("saves/caf\xc3\xa9");
    CHECK((listed && listed->size() == 1 && listed->front().name == "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.sav" &&
           !listed->front().directory));
    CHECK(store.Remove(virtual_path).has_value());
    CHECK(!fs::exists(disk_path));
#if defined(_WIN32)
    CHECK(store.Replace(std::string_view("\xff", 1), Bytes("x")) == std::unexpected(VfsError::Denied));
#endif
}

void TestFailuresKeepOldFile(const fs::path& root) {
    auto saves = platform::WritableDirectory::OpenRoot(root, {.max_file_size = 16});
    REQUIRE(saves);
    auto& store = **saves;
    CHECK(store.Replace("slot.sav", Bytes("old")).has_value());

    CHECK(store.Replace("slot.sav", Bytes("seventeen bytes!!")) == std::unexpected(VfsError::TooLarge));
    CHECK(Disk(root / "slot.sav") == "old");

#if !defined(_WIN32)
    // A write that fails part way, here at the file size limit, leaves no temporary and the old file.
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit original{};
    ::getrlimit(RLIMIT_FSIZE, &original);
    rlimit tight = original;
    tight.rlim_cur = 4;
    ::setrlimit(RLIMIT_FSIZE, &tight);
    const auto partial = store.Replace("slot.sav", Bytes("twelve bytes"));
    ::setrlimit(RLIMIT_FSIZE, &original);
    CHECK(partial == std::unexpected(VfsError::Io));
    CHECK(Disk(root / "slot.sav") == "old");
    CHECK(EntriesOnDisk(root) == 1);
#endif

    fs::create_directory(root / "dir");
    CHECK(store.Replace("dir", Bytes("x")) == std::unexpected(VfsError::Denied));
    CHECK(EntriesOnDisk(root) == 2);
}

void TestLinksAreRefused(const fs::path& root) {
    fs::create_directories(root / "outside");
    std::ofstream(root / "outside/secret") << "secret";
    auto saves = platform::WritableDirectory::OpenRoot(root / "store");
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

    CHECK(store.Stat("link") == std::unexpected(VfsError::Denied));
    CHECK(store.Stat("link/below") == std::unexpected(VfsError::Denied));
    CHECK(store.Open("dirlink/secret") == std::unexpected(VfsError::Denied));
    CHECK(store.Replace("dirlink/new", Bytes("planted")) == std::unexpected(VfsError::Denied));
    CHECK(!fs::exists(root / "outside/new"));
    const auto listed = store.List("");
    CHECK((listed && listed->empty()));

    // Replacing a link swaps the link itself for a regular file; the target is untouched.
    CHECK(store.Replace("link", Bytes("mine")).has_value());
    CHECK(Disk(root / "outside/secret") == "secret");
    CHECK(Disk(root / "store/link") == "mine");
    CHECK(!fs::is_symlink(root / "store/link"));
    const fs::path linked_root = root / "linked-store";
    fs::create_directory_symlink(root / "outside", linked_root);
    CHECK(platform::WritableDirectory::OpenRoot(linked_root) == std::unexpected(VfsError::Denied));
}
} // namespace

// A regular file over a lower directory hides it in host mounts exactly as in memory mounts.
void TestFileHidesLower(const fs::path& root) {
    auto made = platform::WritableDirectory::OpenRoot(root);
    REQUIRE(made);
    const std::shared_ptr<platform::WritableDirectory> store = std::move(*made);
    CHECK(store->Replace("a", Bytes("f")).has_value());
    CHECK(store->Stat("a/x") == std::unexpected(VfsError::NotFound));
    CHECK(store->Replace("a/y", Bytes("y")) == std::unexpected(VfsError::Denied)); // cannot write under a file
    const auto directory = platform::MakeDirectoryMount(root);
    CHECK((directory && (*directory)->Stat("a/x") == std::unexpected(VfsError::NotFound)));

    io::Vfs table;
    const auto lower = table.Add(*io::MakeMemoryMount({{"a/x", {std::byte{1}}}}), 0);
    table.Add(store, 1);
    CHECK(table.Resolve("a/x") == std::unexpected(VfsError::NotFound));
    const auto report = table.Overlaps();
    const std::vector<io::Vfs::Overlap> wanted{{"a/x", {lower}, std::unexpected(VfsError::NotFound)}};
    CHECK((report && *report == wanted));
}

TEST_CASE("foundation_host_writable_directory") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    TestOverlayAndReplace(root / "overlay");
    TestUnicodeNames(root / "unicode");
    TestFailuresKeepOldFile(root / "failures");
    TestLinksAreRefused(root / "links");
    TestFileHidesLower(root / "hides");
}

TEST_CASE("foundation_host_files") {
    using namespace platform;
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    auto path = root / "slots" / "manual";
    ReplaceFile(path, "old");
    ReplaceFile(path, "new data");
    CHECK(ReadFile(path, 8) == "new data");
    CHECK_THROWS_AS(ReadFile(path, 7), std::runtime_error);
    CHECK_THROWS_AS(ReadFile(root / "missing", 8), std::runtime_error);

    std::error_code error;
    fs::create_symlink(path, root / "link", error);
#if !defined(_WIN32)
    REQUIRE_FALSE(error);
    CHECK_THROWS_AS(ReadFile(root / "link", 8), std::runtime_error);
#else
    if (!error) CHECK_THROWS_AS(ReadFile(root / "link", 8), std::runtime_error);
#endif
    CHECK_THROWS_AS(ReplaceFile(root / "slots", "invalid"), std::runtime_error);
    CHECK(ReadFile(path, 8) == "new data");
}

TEST_CASE("foundation_host_writable_directory_path_confinement") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    fs::create_directories(root / "outside");
    std::ofstream(root / "outside/secret") << "top-secret";

    auto saves = platform::WritableDirectory::OpenRoot(root / "store");
    REQUIRE(saves);
    auto& store = **saves;
    REQUIRE(store.Replace("sub/inside.sav", Bytes("ok")).has_value());

    // WritableDirectory enforces NormalizePath on Stat, Open, and List.
    CHECK(store.Stat("../outside/secret") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Open("../outside/secret") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.List("../outside") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Stat("/etc/passwd") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Open("/etc/passwd") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.List("/etc") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Stat(".") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Open(".") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.List(".") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Stat("") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.Open("") == std::unexpected(VfsError::InvalidPath));
    CHECK(store.List("sub/") == std::unexpected(VfsError::InvalidPath));

    auto st = store.Stat("SUB/INSIDE.SAV;1");
    REQUIRE(st.has_value());
    CHECK(st->size == 2u);
    auto opened = store.Open("SUB/INSIDE.SAV;1");
    REQUIRE(opened.has_value());
    CHECK((*opened)->size() == 2u);

    // Backend rooted primitives reject .., ., empty segments, and absolute paths directly.
    auto root_handle = platform::backend::OpenRoot(root / "store", platform::backend::RootAccess::Read);
    REQUIRE(root_handle.has_value());
    CHECK(platform::backend::OpenDirectory(*root_handle, "..") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenDirectory(*root_handle, ".") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenDirectory(*root_handle, "sub//nested") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenDirectory(*root_handle, "sub/") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenDirectory(*root_handle, "/etc") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenFile(*root_handle, "../outside/secret") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenFile(*root_handle, "/etc/passwd") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenFile(*root_handle, ".") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenRelative(*root_handle, "/sub/inside.sav") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenRelative(*root_handle, "sub//inside.sav") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenRelative(*root_handle, "sub/./inside.sav") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::OpenRelative(*root_handle, "sub/../sub/inside.sav") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::StatEntry(*root_handle, "../outside/secret") == std::unexpected(VfsError::Denied));
    CHECK(platform::backend::StatEntry(*root_handle, "/etc/passwd") == std::unexpected(VfsError::Denied));
}
