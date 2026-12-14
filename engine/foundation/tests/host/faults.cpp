// Linked with -Wl,--wrap=readdir,--wrap=fstatat,--wrap=fsync so host failures can be injected.
#include <foundation/host/directory_mount.hpp>
#include <foundation/host/writable_directory.hpp>

#include "../check.hpp"

#include <cerrno>
#include <dirent.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
bool fail_readdir = false;
bool fail_fstatat = false;
bool fail_directory_fsync = false;
}

extern "C" {
dirent* __real_readdir(DIR* directory);
int __real_fstatat(int directory, const char* name, struct stat* status, int flags);
int __real_fsync(int fd);

dirent* __wrap_readdir(DIR* directory) {
    if (!fail_readdir) return __real_readdir(directory);
    errno = EIO;
    return nullptr;
}

int __wrap_fstatat(int directory, const char* name, struct stat* status, int flags) {
    if (!fail_fstatat) return __real_fstatat(directory, name, status, flags);
    errno = EIO;
    return -1;
}

int __wrap_fsync(int fd) {
    struct stat status {};
    if (fail_directory_fsync && ::fstat(fd, &status) == 0 && S_ISDIR(status.st_mode)) {
        errno = EIO;
        return -1;
    }
    return __real_fsync(fd);
}
}

int main() {
    namespace fs = std::filesystem;
    using namespace foundation;
    using io::vfs_error;
    const auto root = fs::temp_directory_path() / ("host-faults-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / "one");
    fs::create_directories(root / "empty");
    std::ofstream(root / "one/file") << "x";

    // Enumeration errors fail the mount instead of publishing a partial one; an empty directory is fine.
    CHECK(host::make_directory_mount(root / "empty").has_value());
    fail_readdir = true;
    CHECK(host::make_directory_mount(root / "one") == std::unexpected(vfs_error::io));
    fail_readdir = false;

    auto saves = host::writable_directory::open_root(root / "saves");
    if (!saves) return 1;
    auto& store = **saves;
    CHECK(store.replace("slot", std::as_bytes(std::span("1", 1))).has_value());

    fail_fstatat = true;
    CHECK(store.list("") == std::unexpected(vfs_error::io));
    fail_fstatat = false;

    // A failed directory flush after the rename reports the new file as published, not the old one as kept.
    fail_directory_fsync = true;
    CHECK(store.replace("slot", std::as_bytes(std::span("2", 1))) == std::unexpected(vfs_error::unsynced));
    CHECK(store.remove("slot") == std::unexpected(vfs_error::unsynced));
    fail_directory_fsync = false;
    CHECK(store.stat("slot") == std::unexpected(vfs_error::not_found));

    fs::remove_all(root);
    return test::failures == 0 ? 0 : 1;
}
