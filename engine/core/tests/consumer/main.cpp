#include <engine/core/vfs/vfs.hpp>

int main() {
    const auto files = io::MakeMemoryMount({{"Data/Hello", {std::byte{'H'}, std::byte{'i'}}}});
    if (!files) return 1;
    return io::ReadText(**files, "data/hello", 2) == "Hi" ? 0 : 1;
}
