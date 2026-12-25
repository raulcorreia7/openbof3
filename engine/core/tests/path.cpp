#include <engine/core/vfs/path.hpp>

#include <doctest/doctest.h>
#include <string>

namespace {
using namespace io;

bool FileIs(std::string_view path, std::string_view expected) {
    return NormalizePath(path) == std::string(expected);
}
bool FileFails(std::string_view path, PathError error) {
    return NormalizePath(path) == std::unexpected(error);
}
bool DirIs(std::string_view path, std::string_view expected) {
    return NormalizeDirectory(path) == std::string(expected);
}

void TestCanonical() {
    CHECK(FileIs("data/bin/field.dat", "data/bin/field.dat"));
    CHECK(FileIs("Data\\BIN//Field.DAT;1", "data/bin/field.dat"));
    CHECK(FileIs("./BIN/./WORLD00.DAT", "bin/world00.dat"));
    CHECK(FileIs("SYSTEM.CNF;1", "system.cnf"));
    CHECK(FileIs("README.;1", "readme"));
    CHECK(FileIs("v.1;12", "v.1"));
    CHECK(FileIs("Field.DAT;1/.", "field.dat")); // a trailing "." component changes nothing, like "a/." -> "a"
    CHECK(FileIs("a/.", "a"));
    CHECK(FileIs("caf\xc3\xa9.TXT", "caf\xc3\xa9.txt"));
    CHECK(FileIs("...hidden", "...hidden"));
    CHECK(FileIs(std::string(kMaxComponentSize, 'a'), std::string(kMaxComponentSize, 'a')));
}

void TestRejected() {
    CHECK(FileFails("", PathError::Empty));
    CHECK(FileFails(".", PathError::Empty));
    CHECK(FileFails("bin/", PathError::Empty));
    CHECK(FileFails("bin/;1", PathError::Empty));
    CHECK(FileFails("bin/.;1", PathError::Empty));
    CHECK(FileFails("/bin/a", PathError::Absolute));
    CHECK(FileFails("\\bin\\a", PathError::Absolute));
    CHECK(FileFails("C:/bin/a", PathError::Absolute));
    CHECK(FileFails("c:a", PathError::Absolute));
    CHECK(FileFails("../a", PathError::Traversal));
    CHECK(FileFails("bin/../../a", PathError::Traversal));
    CHECK(FileFails("bin\\..\\a", PathError::Traversal));
    CHECK(FileFails("bin/a:stream", PathError::InvalidCharacter));
    CHECK(FileFails("bin/a\nb", PathError::InvalidCharacter));
    CHECK(FileFails(std::string("a\0b", 3), PathError::InvalidCharacter));
    CHECK(FileFails("bin;1/a", PathError::InvalidCharacter));
    CHECK(FileFails("a;b", PathError::InvalidCharacter));
    CHECK(FileFails("a;", PathError::InvalidCharacter));
    CHECK(FileFails(std::string(kMaxComponentSize + 1, 'a'), PathError::TooLong));
    CHECK(FileFails(std::string(kMaxPathSize + 1, 'a'), PathError::TooLong));
}

void TestDirectory() {
    CHECK(DirIs("", ""));
    CHECK(DirIs(".", ""));
    CHECK(DirIs("BIN/", "bin"));
    CHECK(DirIs("Data\\Bin\\", "data/bin"));
    CHECK(NormalizeDirectory("/") == std::unexpected(PathError::Absolute));
    CHECK(NormalizeDirectory("bin/..") == std::unexpected(PathError::Traversal));
    CHECK(NormalizeDirectory("bin;1") == std::unexpected(PathError::InvalidCharacter));
}
} // namespace

TEST_CASE("foundation_io_path") {

    TestCanonical();
    TestRejected();
    TestDirectory();
}
