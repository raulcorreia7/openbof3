#pragma once

// Headless platform window seam and polling IFileWatcher for shader/asset hot reload.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs.hpp>

#include <unordered_map>
#include <vector>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct WindowDesc {
    Str title = "Engine";
    u32 width = 1280;
    u32 height = 720;
    bool headless = true;
};

class IWindowPlatform {
public:
    virtual ~IWindowPlatform() = default;
    [[nodiscard]] virtual bool initialize(const WindowDesc& desc) = 0;
    virtual void poll_events() = 0;
    [[nodiscard]] virtual bool should_close() const noexcept = 0;
    [[nodiscard]] virtual UVec2 framebuffer_size() const noexcept = 0;
    virtual void shutdown() = 0;
};

// Deterministic headless platform driver (zero host display or audio usage).
class HeadlessPlatform final : public IWindowPlatform {
public:
    bool initialize(const WindowDesc& desc) override;
    void poll_events() override;
    [[nodiscard]] bool should_close() const noexcept override { return closed_; }
    [[nodiscard]] UVec2 framebuffer_size() const noexcept override { return size_; }
    void shutdown() override;

private:
    UVec2 size_{1280, 720};
    bool closed_ = false;
};

// Portable polling file watcher implementing core::IFileWatcher for shader/asset hot reload.
class PollFileWatcher final : public core::IFileWatcher {
public:
    bool watch_directory(StrView directory) override;
    [[nodiscard]] std::vector<core::FileChangeEvent> poll_changes() override;
    void stop() override;

private:
    std::vector<Str> directories_;
    std::unordered_map<Str, i64> mtimes_;
};

} // namespace engine::client
