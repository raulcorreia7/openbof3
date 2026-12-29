// Linked with -Wl,--wrap=readdir,--wrap=fstatat,--wrap=fsync so host failures can be injected.
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/writable_directory.hpp>

#include <cerrno>
#include <dirent.h>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <sys/stat.h>
#include <unistd.h>

namespace {
bool fail_readdir = false;
bool fail_fstatat = false;
bool fail_directory_fsync = false;
} // namespace

extern "C" {
dirent* RealReaddir(DIR* d) asm("__real_readdir");
int RealFstatat(int d, const char* n, struct stat* s, int f) asm("__real_fstatat");
int RealFsync(int fd) asm("__real_fsync");
dirent* WrapReaddir(DIR* d) asm("__wrap_readdir");
int WrapFstatat(int d, const char* n, struct stat* s, int f) asm("__wrap_fstatat");
int WrapFsync(int fd) asm("__wrap_fsync");

dirent* WrapReaddir(DIR* d) {
    return fail_readdir ? (errno = EIO, nullptr) : RealReaddir(d);
}
int WrapFstatat(int d, const char* n, struct stat* s, int f) {
    return fail_fstatat ? (errno = EIO, -1) : RealFstatat(d, n, s, f);
}
int WrapFsync(int fd) {
    struct stat st{};
    if (fail_directory_fsync && ::fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
        errno = EIO;
        return -1;
    }
    return RealFsync(fd);
}
}

TEST_CASE("core_platform_faults") {
    using io::VfsError;
    const fixtures::TemporaryDirectory tmp;
    const auto root = tmp.Path();
    std::filesystem::create_directories(root / "empty");
    fixtures::WriteTextFile(root / "one/file", "x");

    CHECK(platform::MakeDirectoryMount(root / "empty").has_value());
    fail_readdir = true;
    CHECK(platform::MakeDirectoryMount(root / "one") == std::unexpected(VfsError::Io));
    fail_readdir = false;

    auto saves = platform::WritableDirectory::OpenRoot(root / "saves");
    REQUIRE(saves);
    auto& store = **saves;
    CHECK(store.Replace("slot", std::as_bytes(std::span("1", 1))).has_value());

    fail_fstatat = true;
    CHECK(store.List("") == std::unexpected(VfsError::Io));
    fail_fstatat = false;

    fail_directory_fsync = true;
    CHECK(store.Replace("slot", std::as_bytes(std::span("2", 1))) == std::unexpected(VfsError::Unsynced));
    CHECK(store.Remove("slot") == std::unexpected(VfsError::Unsynced));
    fail_directory_fsync = false;
    CHECK(store.Stat("slot") == std::unexpected(VfsError::NotFound));
}
