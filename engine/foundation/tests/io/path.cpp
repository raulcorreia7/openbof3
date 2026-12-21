#include <foundation/io/path.hpp>

#include <doctest/doctest.h>
#include <string>

namespace {
using namespace foundation::io;

bool file_is(std::string_view path, std::string_view expected) {
    return normalize_path(path) == std::string(expected);
}
bool file_fails(std::string_view path, path_error error) {
    return normalize_path(path) == std::unexpected(error);
}
bool dir_is(std::string_view path, std::string_view expected) {
    return normalize_directory(path) == std::string(expected);
}

void test_canonical() {
    CHECK(file_is("data/bin/field.dat", "data/bin/field.dat"));
    CHECK(file_is("Data\\BIN//Field.DAT;1", "data/bin/field.dat"));
    CHECK(file_is("./BIN/./WORLD00.DAT", "bin/world00.dat"));
    CHECK(file_is("SYSTEM.CNF;1", "system.cnf"));
    CHECK(file_is("README.;1", "readme"));
    CHECK(file_is("v.1;12", "v.1"));
    CHECK(file_is("Field.DAT;1/.", "field.dat")); // a trailing "." component changes nothing, like "a/." -> "a"
    CHECK(file_is("a/.", "a"));
    CHECK(file_is("caf\xc3\xa9.TXT", "caf\xc3\xa9.txt"));
    CHECK(file_is("...hidden", "...hidden"));
    CHECK(file_is(std::string(max_component_size, 'a'), std::string(max_component_size, 'a')));
}

void test_rejected() {
    CHECK(file_fails("", path_error::empty));
    CHECK(file_fails(".", path_error::empty));
    CHECK(file_fails("bin/", path_error::empty));
    CHECK(file_fails("bin/;1", path_error::empty));
    CHECK(file_fails("bin/.;1", path_error::empty));
    CHECK(file_fails("/bin/a", path_error::absolute));
    CHECK(file_fails("\\bin\\a", path_error::absolute));
    CHECK(file_fails("C:/bin/a", path_error::absolute));
    CHECK(file_fails("c:a", path_error::absolute));
    CHECK(file_fails("../a", path_error::traversal));
    CHECK(file_fails("bin/../../a", path_error::traversal));
    CHECK(file_fails("bin\\..\\a", path_error::traversal));
    CHECK(file_fails("bin/a:stream", path_error::invalid_character));
    CHECK(file_fails("bin/a\nb", path_error::invalid_character));
    CHECK(file_fails(std::string("a\0b", 3), path_error::invalid_character));
    CHECK(file_fails("bin;1/a", path_error::invalid_character));
    CHECK(file_fails("a;b", path_error::invalid_character));
    CHECK(file_fails("a;", path_error::invalid_character));
    CHECK(file_fails(std::string(max_component_size + 1, 'a'), path_error::too_long));
    CHECK(file_fails(std::string(max_path_size + 1, 'a'), path_error::too_long));
}

void test_directory() {
    CHECK(dir_is("", ""));
    CHECK(dir_is(".", ""));
    CHECK(dir_is("BIN/", "bin"));
    CHECK(dir_is("Data\\Bin\\", "data/bin"));
    CHECK(normalize_directory("/") == std::unexpected(path_error::absolute));
    CHECK(normalize_directory("bin/..") == std::unexpected(path_error::traversal));
    CHECK(normalize_directory("bin;1") == std::unexpected(path_error::invalid_character));
}
} // namespace

TEST_CASE("foundation_io_path") {

    test_canonical();
    test_rejected();
    test_directory();
}
