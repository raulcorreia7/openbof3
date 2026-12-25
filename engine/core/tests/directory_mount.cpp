#include <engine/core/platform/directory_mount.hpp>
#include <engine/core/platform/files.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <latch>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
  #include <sys/stat.h>
  #include <unistd.h>
#endif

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
void test_links_and_special_files(const fs::path& root) {
    write(root / "secret", "outside");
    write(root / "tree/inside", "inside");
    write(root / "tree/real/x", "x");
    std::error_code error;
    fs::create_symlink(root / "secret", root / "tree/link", error);
    if (error) return; // Link creation needs SeCreateSymbolicLinkPrivilege or Developer Mode.
    fs::create_directory_symlink(root, root / "tree/up", error);
    if (error) return;

    auto tree = platform::make_directory_mount(root / "tree");
    CHECK(tree.has_value());
    if (!tree) return;
    io::vfs table;
    table.add(*tree);
    CHECK(lists(table.list(""), {{"inside", false}, {"real", true}}));
    CHECK(table.stat("link") == std::unexpected(VfsError::not_found));
    CHECK(table.stat("up/secret") == std::unexpected(VfsError::not_found));

    // A directory swapped for a reparse point after indexing is refused, not followed.
    fs::rename(root / "tree/real", root / "tree/moved");
    write(root / "elsewhere/x", "escaped");
    fs::create_directory_symlink(root / "elsewhere", root / "tree/real", error);
    if (!error) CHECK(table.open("real/x") == std::unexpected(VfsError::denied));
    // A file replaced by a reparse point is refused too.
    fs::remove(root / "tree/inside");
    fs::create_symlink(root / "secret", root / "tree/inside", error);
    if (!error) CHECK(table.open("inside") == std::unexpected(VfsError::denied));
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
    CHECK(platform::open_file_source(fs::path(L"NUL")) == std::unexpected(VfsError::denied));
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
