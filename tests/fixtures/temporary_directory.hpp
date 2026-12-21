#pragma once

#include <filesystem>
#include <random>
#include <string>

namespace fixtures {

// Each test owns a fresh directory, even when several presets run concurrently.
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        const auto root = std::filesystem::temp_directory_path();
        std::random_device random;
        do {
            directory_ = root / ("engine_test_" + std::to_string(random()));
        } while (!std::filesystem::create_directory(directory_));
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(directory_, ignored);
    }

    [[nodiscard]] std::filesystem::path path() const { return directory_; }

private:
    std::filesystem::path directory_;
};

} // namespace fixtures
