#pragma once

#include <engine/core/dynlib.hpp>

#include <filesystem>

namespace fixtures {

// Each test owns a fresh directory, even when several presets run concurrently.
class TemporaryDirectory {
public:
    TemporaryDirectory() = default;
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    ~TemporaryDirectory() { engine::core::remove_private_temp_dir(directory_); }

    [[nodiscard]] std::filesystem::path path() const { return directory_; }

private:
    engine::core::Str directory_ = engine::core::create_private_temp_dir("engine_test_").value();
};

} // namespace fixtures
