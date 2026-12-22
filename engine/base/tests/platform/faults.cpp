// Linked with -Wl,--wrap=readdir,--wrap=fstatat,--wrap=fsync so host failures can be injected.
#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/writable_directory.hpp>

#include <cerrno>
#include <dirent.h>
#include <doctest/doctest.h>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
bool fail_readdir = false;
bool fail_fstatat = false;
bool fail_directory_fsync = false;
} // namespace

extern "C" {
dirent* RealReaddir(DIR* directory) asm("__real_readdir");
int RealFstatat(int directory, const char* name, struct stat* status, int flags) asm("__real_fstatat");
int RealFsync(int fd) asm("__real_fsync");

dirent* WrapReaddir(DIR* directory) asm("__wrap_readdir");
int WrapFstatat(int directory, const char* name, struct stat* status, int flags) asm("__wrap_fstatat");
int WrapFsync(int fd) asm("__wrap_fsync");

dirent* WrapReaddir(DIR* directory) {
    if (!fail_readdir) return RealReaddir(directory);
    errno = EIO;
    return nullptr;
}

int WrapFstatat(int directory, const char* name, struct stat* status, int flags) {
    if (!fail_fstatat) return RealFstatat(directory, name, status, flags);
    errno = EIO;
    return -1;
}

int WrapFsync(int fd) {
    struct stat status{};
    if (fail_directory_fsync && ::fstat(fd, &status) == 0 && S_ISDIR(status.st_mode)) {
        errno = EIO;
        return -1;
    }
    return RealFsync(fd);
}
}

TEST_CASE("base_platform_faults") {
    namespace fs = std::filesystem;
    using io::VfsError;
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.Path();
    fs::create_directories(root / "one");
    fs::create_directories(root / "empty");
    std::ofstream(root / "one/file") << "x";

    // Enumeration errors fail the mount instead of publishing a partial one; an empty directory is fine.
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

    // A failed directory flush after the rename reports the new file as published, not the old one as kept.
    fail_directory_fsync = true;
    CHECK(store.Replace("slot", std::as_bytes(std::span("2", 1))) == std::unexpected(VfsError::Unsynced));
    CHECK(store.Remove("slot") == std::unexpected(VfsError::Unsynced));
    fail_directory_fsync = false;
    CHECK(store.Stat("slot") == std::unexpected(VfsError::NotFound));
}
