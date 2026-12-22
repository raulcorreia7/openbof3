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
            m_directory = root / ("engine_test_" + std::to_string(random()));
        } while (!std::filesystem::create_directory(m_directory));
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(m_directory, ignored);
    }

    [[nodiscard]] std::filesystem::path Path() const { return m_directory; }

private:
    std::filesystem::path m_directory;
};

} // namespace fixtures
