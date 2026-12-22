#include <engine/base/io/vfs.hpp>

int main() {
    const auto files = io::make_memory_mount({{"Data/Hello", {std::byte{'H'}, std::byte{'i'}}}});
    if (!files) return 1;
    return io::read_text(**files, "data/hello", 2) == "Hi" ? 0 : 1;
}
