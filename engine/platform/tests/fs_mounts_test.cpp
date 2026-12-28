#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/types.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/fs/writable_directory.hpp>
#include <engine/platform/iso/mount.hpp>

#include "../fs/backend.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <latch>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
  #include <csignal>
  #include <sys/resource.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace directory_mount_section {

namespace {
namespace fs = std::filesystem;
using namespace core;
using io::VfsError;

void Write(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string ReadAll(const io::Vfs& table, std::string_view path) {
    auto source = table.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

std::string ReadRange(const io::ByteSource& source, u64 offset, usize count) {
    std::string out(count, '\0');
    const auto got = source.ReadAt(offset, std::as_writable_bytes(std::span(out)));
    if (!got) return "<error>";
    out.resize(*got);
    return out;
}

bool Lists(const std::expected<std::vector<io::DirEntry>, VfsError>& actual, const std::vector<io::DirEntry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

void TestReadsAndOverlay(const fs::path& root) {
    Write(root / "base/BIN/FIELD.DAT", "base-field");
    Write(root / "base/BIN/WORLD.DAT", "base-world");
    Write(root / "base/readme.txt", "hello");
    Write(root / "mod/bin/field.dat", "mod");
    auto base = platform::MakeDirectoryMount(root / "base");
    auto mod = platform::MakeDirectoryMount(root / "mod");
    CHECK((base.has_value() && mod.has_value()));
    if (!base || !mod) return;

    io::Vfs table;
    table.Add(*base);
    const auto mod_id = table.Add(*mod);
    CHECK(ReadAll(table, "BIN/Field.dat;1") == "mod");
    CHECK(ReadAll(table, "bin/world.dat") == "base-world");
    CHECK(table.Stat("readme.txt")->size == 5);
    CHECK(Lists(table.List("bin"), {{"field.dat", false}, {"world.dat", false}}));
    CHECK(Lists(table.List(""), {{"bin", true}, {"readme.txt", false}}));
    CHECK(table.Stat("bin/none") == std::unexpected(VfsError::NotFound));
    table.Remove(mod_id);
    CHECK(ReadAll(table, "bin/field.dat") == "base-field");

    std::array<std::byte, 4> out{};
    CHECK((table.ReadRange("bin/world.dat", 5, out) == 4u && out[0] == std::byte{'w'}));
    CHECK(table.ReadRange("bin/world.dat", 11, out) == std::unexpected(VfsError::OutOfRange));
}

#if !defined(_WIN32)
void TestLinksAndSpecialFiles(const fs::path& root) {
    Write(root / "secret", "outside");
    Write(root / "tree/inside", "inside");
    Write(root / "tree/real/x", "x");
    fs::create_symlink(root / "secret", root / "tree/link");
    fs::create_directory_symlink(root, root / "tree/up");
    ::mkfifo((root / "tree/pipe").c_str(), 0600);

    auto tree = platform::MakeDirectoryMount(root / "tree");
    CHECK(tree.has_value());
    if (!tree) return;
    io::Vfs table;
    table.Add(*tree);
    CHECK(Lists(table.List(""), {{"inside", false}, {"real", true}}));
    CHECK(table.Stat("link") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("up/secret") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("pipe") == std::unexpected(VfsError::NotFound));

    // A directory swapped for a link after indexing is refused, not followed.
    fs::rename(root / "tree/real", root / "tree/moved");
    Write(root / "elsewhere/x", "escaped");
    fs::create_directory_symlink(root / "elsewhere", root / "tree/real");
    CHECK(table.Open("real/x") == std::unexpected(VfsError::Denied));
    // A file replaced by a link is refused too.
    fs::remove(root / "tree/inside");
    fs::create_symlink(root / "secret", root / "tree/inside");
    CHECK(table.Open("inside") == std::unexpected(VfsError::Denied));
}
#else
void TestLinksAndSpecialFiles(const fs::path& root) {
    Write(root / "secret", "outside");
    Write(root / "tree/inside", "inside");
    Write(root / "tree/real/x", "x");
    std::error_code error;
    fs::create_symlink(root / "secret", root / "tree/link", error);
    if (error) return; // Link creation needs SeCreateSymbolicLinkPrivilege or Developer Mode.
    fs::create_directory_symlink(root, root / "tree/up", error);
    if (error) return;

    auto tree = platform::MakeDirectoryMount(root / "tree");
    CHECK(tree.has_value());
    if (!tree) return;
    io::Vfs table;
    table.Add(*tree);
    CHECK(Lists(table.List(""), {{"inside", false}, {"real", true}}));
    CHECK(table.Stat("link") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("up/secret") == std::unexpected(VfsError::NotFound));

    // A directory swapped for a reparse point after indexing is refused, not followed.
    fs::rename(root / "tree/real", root / "tree/moved");
    Write(root / "elsewhere/x", "escaped");
    fs::create_directory_symlink(root / "elsewhere", root / "tree/real", error);
    if (!error) CHECK(table.Open("real/x") == std::unexpected(VfsError::Denied));
    // A file replaced by a reparse point is refused too.
    fs::remove(root / "tree/inside");
    fs::create_symlink(root / "secret", root / "tree/inside", error);
    if (!error) CHECK(table.Open("inside") == std::unexpected(VfsError::Denied));
}
#endif

void TestRejectedTrees(const fs::path& root) {
#if !defined(_WIN32)
    Write(root / "case/A.BIN", "1");
    Write(root / "case/a.bin", "2");
    CHECK(platform::MakeDirectoryMount(root / "case") == std::unexpected(VfsError::Ambiguous));
    Write(root / "colon/a:b", "1");
    CHECK(platform::MakeDirectoryMount(root / "colon") == std::unexpected(VfsError::InvalidPath));
#endif
    Write(root / "many/a", "1");
    Write(root / "many/b", "2");
    CHECK(platform::MakeDirectoryMount(root / "many", {.max_files = 1}) == std::unexpected(VfsError::TooLarge));
    Write(root / "deep/1/2/3/f", "1");
    CHECK(platform::MakeDirectoryMount(root / "deep", {.max_depth = 2}) == std::unexpected(VfsError::TooLarge));
    CHECK(platform::MakeDirectoryMount(root / "deep", {.max_depth = 3}).has_value());
    CHECK(platform::MakeDirectoryMount(root / "missing") == std::unexpected(VfsError::NotFound));
    CHECK(platform::MakeDirectoryMount(root / "many/a") == std::unexpected(VfsError::Denied));
}

void TestOpenFileSource(const fs::path& root) {
    Write(root / "bytes.bin", "0123456789");

    auto source = platform::OpenFileSource(root / "bytes.bin");
    REQUIRE(source);
    CHECK((*source)->size() == 10);
    std::array<std::byte, 4> out{};
    CHECK(ReadRange(**source, 0, 4) == "0123");
    CHECK(ReadRange(**source, 8, 4) == "89");
    CHECK(ReadRange(**source, 10, 4).empty());
    CHECK((**source).ReadAt(10, out) == 0u);
    CHECK((**source).ReadAt(0, std::span<std::byte>()) == 0u);
    CHECK((**source).ReadAt(11, out) == std::unexpected(io::ReadError::OutOfRange));
    CHECK((**source).ReadAt(std::numeric_limits<u64>::max(), out) == std::unexpected(io::ReadError::OutOfRange));

    {
        struct CurrentDirectory {
            fs::path previous = fs::current_path();
            explicit CurrentDirectory(const fs::path& next) { fs::current_path(next); }
            ~CurrentDirectory() { fs::current_path(previous); }
        } cwd(root);
        const auto relative = fs::relative(root / "bytes.bin", fs::current_path());
        CHECK_FALSE(relative.is_absolute());
        auto by_relative = platform::OpenFileSource(relative);
        REQUIRE(by_relative);
        CHECK(ReadRange(**by_relative, 0, 10) == "0123456789");
    }

    auto pinned = platform::OpenFileSource(root / "bytes.bin");
    REQUIRE(pinned);
    fs::rename(root / "bytes.bin", root / "renamed.bin");
    CHECK(ReadRange(**pinned, 0, 10) == "0123456789");
    CHECK(platform::OpenFileSource(root / "bytes.bin") == std::unexpected(VfsError::NotFound));
    auto moved = platform::OpenFileSource(root / "renamed.bin");
    REQUIRE(moved);
    CHECK(ReadRange(**moved, 0, 10) == "0123456789");

    auto replaced = platform::OpenFileSource(root / "renamed.bin");
    REQUIRE(replaced);
    platform::ReplaceFile(root / "renamed.bin", "replacement");
    CHECK(ReadRange(**replaced, 0, 10) == "0123456789");
    auto fresh = platform::OpenFileSource(root / "renamed.bin");
    REQUIRE(fresh);
    CHECK(ReadRange(**fresh, 0, 11) == "replacement");

    auto truncated = platform::OpenFileSource(root / "renamed.bin");
    REQUIRE(truncated);
    fs::resize_file(root / "renamed.bin", 4);
    CHECK(ReadRange(**truncated, 0, 11) == "<error>");

    fs::create_directories(root / "dir");
    CHECK(platform::OpenFileSource(root / "dir") == std::unexpected(VfsError::Denied));
    CHECK(platform::OpenFileSource(root / "missing.bin") == std::unexpected(VfsError::NotFound));
#if !defined(_WIN32)
    ::mkfifo((root / "fifo").c_str(), 0600);
    CHECK(platform::OpenFileSource(root / "fifo") == std::unexpected(VfsError::Denied));
    fs::create_symlink(root / "renamed.bin", root / "link.bin");
    CHECK(platform::OpenFileSource(root / "link.bin") == std::unexpected(VfsError::Denied));
#else
    CHECK(platform::OpenFileSource(fs::path(L"NUL")) == std::unexpected(VfsError::Denied));
    CHECK(platform::open_file_source(fs::path(L"\\\\.\\NUL")) == std::unexpected(VfsError::denied));
    std::error_code error;
    fs::create_symlink(root / "renamed.bin", root / "link.bin", error);
    if (!error) CHECK(platform::open_file_source(root / "link.bin") == std::unexpected(VfsError::denied));
#endif
}

void TestUnicodeNames(const fs::path& root) {
    const fs::path folder = fs::path(u8"caf\u00e9");
    const fs::path filename = fs::path(u8"\u65e5\u672c\u8a9e.TXT");
    const std::string virtual_folder = "caf\xc3\xa9";
    const std::string virtual_name = "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.txt";
    const fs::path path = root / folder / filename;
    fs::create_directories(path.parent_path());
    platform::ReplaceFile(path, "unicode");
    CHECK(platform::ReadFile(path, 7) == "unicode");

    auto mount = platform::MakeDirectoryMount(root);
    REQUIRE(mount);
    io::Vfs table;
    table.Add(*mount);
    CHECK(ReadAll(table, virtual_folder + "/" + virtual_name) == "unicode");
    CHECK(Lists(table.List(virtual_folder), {{virtual_name, false}}));

    auto pinned = platform::OpenFileSource(path);
    REQUIRE(pinned);
    const fs::path moved = root / folder / fs::path(u8"renamed-\u65e5\u672c\u8a9e.txt");
    fs::rename(path, moved);
    CHECK(ReadRange(**pinned, 0, 7) == "unicode");
    CHECK(platform::OpenFileSource(path) == std::unexpected(VfsError::NotFound));
    auto reopened = platform::OpenFileSource(moved);
    REQUIRE(reopened);
    CHECK(ReadRange(**reopened, 0, 7) == "unicode");
}

void TestParallelReads(const fs::path& root) {
    std::string payload(4096, '\0');
    for (usize i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 131 + 7) & 0xff);
    Write(root / "parallel.bin", payload);

    auto mount = platform::MakeDirectoryMount(root);
    REQUIRE(mount);
    auto source = platform::OpenFileSource(root / "parallel.bin");
    REQUIRE(source);

    constexpr usize kWorkers = 4;
    constexpr usize kRounds = 100;
    std::latch start{1};
    std::array<bool, kWorkers> passed{};
    std::vector<std::thread> threads;
    threads.reserve(kWorkers);
    for (usize worker = 0; worker < kWorkers; ++worker) {
        threads.emplace_back([&, worker] {
            bool good = true;
            start.wait();
            for (usize round = 0; round < kRounds && good; ++round) {
                const u64 offset = (worker * 509 + round * 97) % (payload.size() - 64);
                const usize length = 1 + ((worker * 31 + round * 13) % 64);
                const std::string_view expected = std::string_view(payload).substr(static_cast<usize>(offset), length);
                std::string direct(length, '\0');
                const auto got = (*source)->ReadAt(offset, std::as_writable_bytes(std::span(direct)));
                good = got && *got == length && direct == expected;
                if (!good) break;

                auto opened = (*mount)->Open("parallel.bin");
                if (!opened) {
                    good = false;
                    break;
                }
                std::string via_mount(length, '\0');
                const auto read = (*opened)->ReadAt(offset, std::as_writable_bytes(std::span(via_mount)));
                good = read && *read == length && via_mount == direct;
            }
            passed[worker] = good;
        });
    }
    start.count_down();
    for (auto& thread : threads) thread.join();
    for (const bool result : passed) CHECK(result);
}

void TestTruncatedFile(const fs::path& root) {
    Write(root / "shrink/f", "0123456789");
    auto mount = platform::MakeDirectoryMount(root / "shrink");
    REQUIRE(mount);
    auto source = (*mount)->Open("f");
    REQUIRE(source);
    fs::resize_file(root / "shrink/f", 4);
    std::array<std::byte, 10> out{};
    CHECK((*source)->ReadAt(0, out) == std::unexpected(io::ReadError::SourceFailed));
    CHECK((*source)->ReadAt(0, std::span(out).first(4)) == 4u);
}
} // namespace

TEST_CASE("foundation_host_directory_mount") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    TestReadsAndOverlay(root / "overlay");
    TestLinksAndSpecialFiles(root / "links");
    TestRejectedTrees(root / "rejected");
    TestOpenFileSource(root / "source");
    TestUnicodeNames(root / "unicode");
    TestParallelReads(root / "parallel");
    TestTruncatedFile(root / "truncated");
}

} // namespace directory_mount_section

namespace writable_directory_section {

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

} // namespace writable_directory_section

namespace source_mount_test_section {

namespace {
namespace fs = std::filesystem;
using namespace core;
using io::Vfs;
using io::VfsError;
using platform::kIsoSectorBytes;
using platform::kMode2SectorBytes;
using platform::kRawSectorBytes;

void WriteTextFile(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void WriteBinaryFile(const fs::path& path, ByteSpan bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
}

std::string ReadAllMount(const io::Mount& mount, std::string_view path) {
    auto src = mount.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (read && *read == out.size()) ? out : "<short>";
}

std::string ReadAllVfs(const Vfs& vfs, std::string_view path) {
    auto src = vfs.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (read && *read == out.size()) ? out : "<short>";
}

struct SyntheticEntry {
    std::string path;
    std::string bytes;
    bool mode2_xa = false;
};

struct IsoNode {
    std::string name;
    bool directory = false;
    bool mode2_xa = false;
    std::string bytes;
    std::vector<IsoNode> children;
    u32 lba = 0u;
};

IsoNode& EnsureDir(IsoNode& parent, std::string_view name) {
    for (auto& child : parent.children) {
        if (child.directory && child.name == name) return child;
    }
    IsoNode created{};
    created.name = std::string(name);
    created.directory = true;
    parent.children.push_back(std::move(created));
    return parent.children.back();
}

void InsertNode(IsoNode& root, std::string_view path, std::string bytes, bool mode2_xa) {
    const usize slash = path.find('/');
    if (slash == std::string_view::npos) {
        IsoNode file{};
        file.name = std::string(path);
        file.bytes = std::move(bytes);
        file.mode2_xa = mode2_xa;
        root.children.push_back(std::move(file));
        return;
    }
    InsertNode(EnsureDir(root, path.substr(0u, slash)), path.substr(slash + 1u), std::move(bytes), mode2_xa);
}

u32 AssignLbas(IsoNode& node, u32 next_lba) {
    for (auto& child : node.children) {
        if (child.directory) {
            child.lba = next_lba++;
            next_lba = AssignLbas(child, next_lba);
        } else {
            const u32 sectors = static_cast<u32>((child.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
            child.lba = sectors == 0u ? 0u : next_lba;
            next_lba += sectors;
        }
    }
    return next_lba;
}

void PutLe32(std::vector<byte>& buf, usize off, u32 val) {
    buf[off] = static_cast<byte>(val & 0xFFu);
    buf[off + 1u] = static_cast<byte>((val >> 8u) & 0xFFu);
    buf[off + 2u] = static_cast<byte>((val >> 16u) & 0xFFu);
    buf[off + 3u] = static_cast<byte>((val >> 24u) & 0xFFu);
}

void WriteDirTree(std::vector<byte>& iso, const IsoNode& node, std::vector<bool>& mode2_sectors) {
    usize cursor = static_cast<usize>(node.lba) * kIsoSectorBytes;
    for (const auto& child : node.children) {
        std::string name = child.name;
        for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<u8>(ch)));
        if (!child.directory) name += ";1";
        const usize pad = (name.size() & 1u) == 0u ? 1u : 0u;
        const usize xa_su = child.mode2_xa ? 14u : 0u;
        const usize rec_len = 33u + name.size() + pad + xa_su;
        iso[cursor] = static_cast<byte>(rec_len);
        PutLe32(iso, cursor + 2u, child.lba);
        PutLe32(iso, cursor + 10u,
                child.directory ? static_cast<u32>(kIsoSectorBytes) : static_cast<u32>(child.bytes.size()));
        iso[cursor + 25u] = child.directory ? byte{0x02} : byte{0x00};
        iso[cursor + 32u] = static_cast<byte>(name.size());
        std::memcpy(iso.data() + cursor + 33u, name.data(), name.size());
        if (child.mode2_xa) {
            const usize su = cursor + 33u + name.size() + pad;
            // Big-endian XA attributes: Form-2 (0x1000) | Interleaved (0x2000)
            iso[su + 4u] = byte{0x30};
            iso[su + 5u] = byte{0x00};
            iso[su + 6u] = byte{'X'};
            iso[su + 7u] = byte{'A'};
        }
        cursor += rec_len;
        if (child.directory) {
            WriteDirTree(iso, child, mode2_sectors);
        } else if (!child.bytes.empty()) {
            std::memcpy(iso.data() + static_cast<usize>(child.lba) * kIsoSectorBytes, child.bytes.data(),
                        child.bytes.size());
            if (child.mode2_xa) {
                const u32 count = static_cast<u32>((child.bytes.size() + kIsoSectorBytes - 1u) / kIsoSectorBytes);
                for (u32 s = 0u; s < count; ++s) mode2_sectors[child.lba + s] = true;
            }
        }
    }
}

enum class SectorFormat : u8 { Iso2048, Mode22336, Mode22352 };

std::vector<byte> BuildSyntheticImage(const std::vector<SyntheticEntry>& entries, SectorFormat fmt) {
    IsoNode root{};
    root.directory = true;
    root.lba = 17u;
    for (const auto& entry : entries) InsertNode(root, entry.path, entry.bytes, entry.mode2_xa);
    const u32 next = AssignLbas(root, 18u);
    const u32 sectors = std::max<u32>(next, 19u);
    std::vector<byte> logical(static_cast<usize>(sectors) * kIsoSectorBytes, byte{0});
    std::vector<bool> mode2_sectors(sectors, false);

    const usize pvd = 16u * kIsoSectorBytes;
    logical[pvd] = byte{0x01};
    std::memcpy(logical.data() + pvd + 1u, "CD001", 5u);
    logical[pvd + 6u] = byte{0x01};
    PutLe32(logical, pvd + 156u + 2u, 17u);
    PutLe32(logical, pvd + 156u + 10u, static_cast<u32>(kIsoSectorBytes));
    WriteDirTree(logical, root, mode2_sectors);

    if (fmt == SectorFormat::Iso2048) return logical;

    constexpr std::array<byte, 12> kSync = {
        byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
        byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
    };
    const usize stride = fmt == SectorFormat::Mode22352 ? kRawSectorBytes : kMode2SectorBytes;
    const usize data_off = fmt == SectorFormat::Mode22352 ? 24u : 8u;
    std::vector<byte> out(static_cast<usize>(sectors) * stride, byte{0});
    for (usize s = 0u; s < sectors; ++s) {
        byte* dst = out.data() + s * stride;
        if (fmt == SectorFormat::Mode22352) std::memcpy(dst, kSync.data(), kSync.size());
        const byte submode = mode2_sectors[s] ? byte{0x24} : byte{0x08};
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x02}, submode, byte{0x01},
                                         byte{0x01}, byte{0x02}, submode, byte{0x01}};
        std::memcpy(dst + data_off - 8u, sub.data(), sub.size());
        std::memcpy(dst + data_off, logical.data() + s * kIsoSectorBytes, kIsoSectorBytes);
    }
    return out;
}

std::vector<byte> BuildStoredZip(std::string_view name, std::string_view payload) {
    const u32 crc = Crc32(std::as_bytes(std::span{payload}));
    std::vector<byte> out;
    // Local file header
    AppendLe<u32>(out, 0x04034b50u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u); // stored
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0x0021u);
    AppendLe<u32>(out, crc);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u16>(out, static_cast<u16>(name.size()));
    AppendLe<u16>(out, 0u);
    for (char c : name) out.push_back(static_cast<byte>(c));
    for (char c : payload) out.push_back(static_cast<byte>(c));

    const u32 cd_offset = static_cast<u32>(out.size());
    // Central directory header
    AppendLe<u32>(out, 0x02014b50u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 20u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0x0021u);
    AppendLe<u32>(out, crc);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u16>(out, static_cast<u16>(name.size()));
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u32>(out, 0u);
    AppendLe<u32>(out, 0u);
    for (char c : name) out.push_back(static_cast<byte>(c));
    const u32 cd_size = static_cast<u32>(out.size()) - cd_offset;

    // EOCD
    AppendLe<u32>(out, 0x06054b50u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 0u);
    AppendLe<u16>(out, 1u);
    AppendLe<u16>(out, 1u);
    AppendLe<u32>(out, cd_size);
    AppendLe<u32>(out, cd_offset);
    AppendLe<u16>(out, 0u);
    return out;
}

} // namespace

TEST_CASE("platform::MakeIsoMount handles 2048/2336/2352 strides, CUE sheets, Form-1 and Mode-2 XA streams") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();

    std::string stream_payload(2u * kIsoSectorBytes, '\x5A');
    std::memcpy(stream_payload.data(), "STREAM-SEC0", 11u);
    std::memcpy(stream_payload.data() + kIsoSectorBytes, "STREAM-SEC1", 11u);

    const std::vector<SyntheticEntry> entries = {
        {"DATA/CONFIG.TXT", "alpha-beta", false},
        {"MEDIA/CLIP.STR", stream_payload, true},
    };

    for (const auto& [fmt, filename] : std::array<std::pair<SectorFormat, const char*>, 3>{{
             {SectorFormat::Iso2048, "disc_2048.iso"},
             {SectorFormat::Mode22336, "disc_2336.bin"},
             {SectorFormat::Mode22352, "disc_2352.bin"},
         }}) {
        const fs::path image_path = root / filename;
        WriteBinaryFile(image_path, BuildSyntheticImage(entries, fmt));

        auto mount = platform::MakeIsoMount(image_path);
        REQUIRE(mount.has_value());

        Vfs vfs;
        vfs.Add(*mount);
        CHECK(ReadAllVfs(vfs, "DATA/CONFIG.TXT;1") == "alpha-beta");
        CHECK(ReadAllVfs(vfs, "data/config.txt") == "alpha-beta");
        CHECK(vfs.Stat("data")->directory);

        auto stream_stat = vfs.Stat("media/clip.str");
        REQUIRE(stream_stat.has_value());
        if (fmt == SectorFormat::Iso2048) {
            CHECK(stream_stat->size == 2u * kIsoSectorBytes);
        } else {
            CHECK(stream_stat->size == 2u * kMode2SectorBytes);
            auto src = vfs.Open("media/clip.str");
            REQUIRE(src.has_value());
            std::array<byte, kMode2SectorBytes> sec0{};
            std::array<byte, kMode2SectorBytes> sec1{};
            REQUIRE(io::ReadExact(**src, 0u, sec0).has_value());
            REQUIRE(io::ReadExact(**src, kMode2SectorBytes, sec1).has_value());
            CHECK(sec0[2] == byte{0x24});
            CHECK(std::memcmp(sec0.data() + 8u, "STREAM-SEC0", 11u) == 0);
            CHECK(std::memcmp(sec1.data() + 8u, "STREAM-SEC1", 11u) == 0);
        }
    }

    // CUE sheet resolution (case-insensitive track filename)
    WriteTextFile(root / "image.cue", "FILE \"DISC_2352.BIN\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");
    auto cue_mount = platform::MakeIsoMount(root / "image.cue");
    REQUIRE(cue_mount.has_value());
    CHECK(ReadAllMount(**cue_mount, "data/config.txt") == "alpha-beta");
}

TEST_CASE("platform::MakeSourceMount and MountSourceIntoVfs support ISO, ZIP, extracted folders, and hybrid overlays") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();

    // 1. Archive (.zip)
    const fs::path zip_path = root / "archive.zip";
    WriteBinaryFile(zip_path, BuildStoredZip("ASSETS/HELLO.TXT", "from-zip"));
    auto zip_mount = platform::MakeSourceMount(zip_path);
    REQUIRE(zip_mount.has_value());
    CHECK(ReadAllMount(**zip_mount, "assets/hello.txt") == "from-zip");

    // 2. Extracted folder with mixed case, ;1 suffix, and raw 2352 -> 2336 Mode-2 normalization
    const fs::path folder = root / "extracted";
    WriteTextFile(folder / "SUB/INFO.TXT;1", "folder-text");
    std::vector<byte> raw_stream(2u * kRawSectorBytes, byte{0});
    constexpr std::array<byte, 12> kSync = {
        byte{0x00}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF},
        byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0xFF}, byte{0x00},
    };
    for (usize s = 0u; s < 2u; ++s) {
        byte* dst = raw_stream.data() + s * kRawSectorBytes;
        std::memcpy(dst, kSync.data(), kSync.size());
        const std::array<byte, 8> sub = {byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01},
                                         byte{0x01}, byte{0x01}, byte{0x24}, byte{0x01}};
        std::memcpy(dst + 16u, sub.data(), sub.size());
        dst[24u] = static_cast<byte>(0xA0u + s);
    }
    WriteBinaryFile(folder / "MEDIA/AUDIO.STR", raw_stream);

    auto dir_mount = platform::MakeSourceMount(folder);
    REQUIRE(dir_mount.has_value());
    Vfs dir_vfs;
    dir_vfs.Add(*dir_mount);
    CHECK(ReadAllVfs(dir_vfs, "sub/info.txt") == "folder-text");
    auto norm_stat = dir_vfs.Stat("media/audio.str");
    REQUIRE(norm_stat.has_value());
    CHECK(norm_stat->size == 2u * kMode2SectorBytes);
    auto norm_src = dir_vfs.Open("media/audio.str");
    REQUIRE(norm_src.has_value());
    std::array<byte, kMode2SectorBytes> sec{};
    REQUIRE(io::ReadExact(**norm_src, kMode2SectorBytes, sec).has_value());
    CHECK(sec[2] == byte{0x24});
    CHECK(sec[8] == byte{0xA1});

    // 3. Hybrid folder (optical image at base priority + loose files layered above it)
    const fs::path hybrid = root / "hybrid";
    WriteBinaryFile(hybrid / "base.iso", BuildSyntheticImage(
                                             {
                                                 {"DATA/BASE.TXT", "image-base", false},
                                                 {"DATA/OVERRIDE.TXT", "image-old", false},
                                             },
                                             SectorFormat::Iso2048));
    WriteTextFile(hybrid / "DATA/OVERRIDE.TXT", "loose-new");
    WriteTextFile(hybrid / "DATA/EXTRA.TXT", "loose-extra");

    Vfs hybrid_vfs;
    auto ids = platform::MountSourceIntoVfs(hybrid_vfs, hybrid, 10);
    REQUIRE(ids.has_value());
    CHECK(ids->size() == 2u);
    CHECK(ReadAllVfs(hybrid_vfs, "data/base.txt") == "image-base");
    CHECK(ReadAllVfs(hybrid_vfs, "data/override.txt") == "loose-new");
    CHECK(ReadAllVfs(hybrid_vfs, "data/extra.txt") == "loose-extra");
    CHECK(hybrid_vfs.Stat("base.iso") == std::unexpected(VfsError::NotFound));

    auto hybrid_single = platform::MakeSourceMount(hybrid);
    REQUIRE(hybrid_single.has_value());
    CHECK(ReadAllMount(**hybrid_single, "data/base.txt") == "image-base");
    CHECK(ReadAllMount(**hybrid_single, "data/override.txt") == "loose-new");
}

TEST_CASE("platform::MakeIsoMount rejects non-cue masquerading and CUE path escapes") {
    const fixtures::TemporaryDirectory temp;
    const fs::path root = temp.Path();
    const fs::path outside_iso = root / "outside/target.bin";
    const fs::path inside_dir = root / "cue_dir";
    const fs::path inside_iso = inside_dir / "disc.bin";
    const fs::path sub_iso = inside_dir / "sub/track.bin";

    const auto image_bytes = BuildSyntheticImage({{"DATA/OK.TXT", "safe", false}}, SectorFormat::Iso2048);
    WriteBinaryFile(outside_iso, image_bytes);
    WriteBinaryFile(inside_iso, image_bytes);
    WriteBinaryFile(sub_iso, image_bytes);

    // Non-.cue file <= 64 KiB containing a FILE directive must never be parsed as a CUE sheet.
    const fs::path fake_cue = inside_dir / "not_a_cue.txt";
    WriteTextFile(fake_cue, "FILE \"disc.bin\" BINARY\n  TRACK 01 MODE1/2048\n");
    CHECK(platform::MakeIsoMount(fake_cue) == std::unexpected(VfsError::Corrupt));
    CHECK(platform::ResolveCueTrackPath(fake_cue) == std::unexpected(VfsError::InvalidPath));

    // Parent traversal, absolute paths, dot segments, and empty segments must be rejected.
    const fs::path traversal_cue = inside_dir / "traversal.cue";
    WriteTextFile(traversal_cue, "FILE \"../outside/target.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(traversal_cue) == std::unexpected(VfsError::InvalidPath));
    CHECK(platform::ResolveCueTrackPath(traversal_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path abs_cue = inside_dir / "absolute.cue";
    WriteTextFile(abs_cue, "FILE \"/etc/passwd\" BINARY\n");
    CHECK(platform::MakeIsoMount(abs_cue) == std::unexpected(VfsError::InvalidPath));
    CHECK(platform::ResolveCueTrackPath(abs_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path dot_cue = inside_dir / "dot.cue";
    WriteTextFile(dot_cue, "FILE \"./disc.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(dot_cue) == std::unexpected(VfsError::InvalidPath));

    const fs::path empty_seg_cue = inside_dir / "empty_seg.cue";
    WriteTextFile(empty_seg_cue, "FILE \"sub//track.bin\" BINARY\n");
    CHECK(platform::MakeIsoMount(empty_seg_cue) == std::unexpected(VfsError::InvalidPath));

    // Symlinked track file and symlinked subdirectory inside the CUE directory must be denied.
    std::error_code ec;
    fs::create_symlink(outside_iso, inside_dir / "sym_track.bin", ec);
    if (!ec) {
        const fs::path sym_file_cue = inside_dir / "sym_file.cue";
        WriteTextFile(sym_file_cue, "FILE \"sym_track.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(sym_file_cue) == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(sym_file_cue) == std::unexpected(VfsError::Denied));
    }
    ec.clear();
    fs::create_directory_symlink(root / "outside", inside_dir / "sym_sub", ec);
    if (!ec) {
        const fs::path sym_dir_cue = inside_dir / "sym_dir.cue";
        WriteTextFile(sym_dir_cue, "FILE \"sym_sub/target.bin\" BINARY\n");
        CHECK(platform::MakeIsoMount(sym_dir_cue) == std::unexpected(VfsError::Denied));
        CHECK(platform::ResolveCueTrackPath(sym_dir_cue) == std::unexpected(VfsError::Denied));
    }

    // Legitimate relative subdirectory CUE reference with mixed case and backslashes succeeds.
    const fs::path valid_sub_cue = inside_dir / "valid_sub.cue";
    WriteTextFile(valid_sub_cue, "FILE \"SUB\\TRACK.BIN\" BINARY\n");
    auto mounted = platform::MakeIsoMount(valid_sub_cue);
    REQUIRE(mounted.has_value());
    CHECK(ReadAllMount(**mounted, "data/ok.txt") == "safe");
}

} // namespace source_mount_test_section
