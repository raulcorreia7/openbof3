#include <foundation/host/files.hpp>
#include <stdexcept>
#include <unistd.h>

int main() {
    namespace fs = std::filesystem;
    using namespace foundation::host;
    const auto root = fs::temp_directory_path() / ("host-files-" + std::to_string(::getpid()));
    if (!fs::create_directory(root)) return 1;
    auto path = root / "slots" / "manual";
    replace_file(path, "old");
    replace_file(path, "new data");
    if (read_file(path, 8) != "new data") return 2;
    try { read_file(path, 7); return 3; } catch (const std::runtime_error&) {}
    fs::create_symlink(path, root / "link");
    try { read_file(root / "link", 8); return 4; } catch (const std::runtime_error&) {}
    try { replace_file(root / "slots", "invalid"); return 5; } catch (const std::runtime_error&) {}
    if (read_file(path, 8) != "new data") return 6;
    fs::remove_all(root);
}
