#pragma once

// Game-agnostic developer console with bounded mutex-guarded log ring, command registry,
// command history, and translucent RenderFrameOutput drawer.

#include <engine/base/log.hpp>
#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <functional>
#include <mutex>
#include <vector>

namespace client {

using namespace core;
using core::Str;
using core::StrView;

inline constexpr usize kDefaultConsoleLogLines = 128u;
inline constexpr usize kDefaultConsoleHistoryEntries = 32u;

inline constexpr u32 kDevConsoleLayerBase = 9500u;
inline constexpr u32 kDevConsoleBackdropLayer = kDevConsoleLayerBase;
inline constexpr u32 kDevConsoleShapeLayer = kDevConsoleLayerBase + 1u;
inline constexpr u32 kDevConsoleLabelLayer = kDevConsoleLayerBase + 2u;

struct DevConsoleLogEntry {
    u64 sequence = 0u;
    core::LogLevel level = core::LogLevel::Info;
    Str channel;
    Str message;
};

using DevCommandHandler = std::function<Str(StrView args)>;

class DevConsole {
public:
    static constexpr usize kMaxLogLines = kDefaultConsoleLogLines;
    static constexpr usize kMaxHistory = kDefaultConsoleHistoryEntries;

    DevConsole();
    ~DevConsole();

    DevConsole(const DevConsole&) = delete;
    DevConsole& operator=(const DevConsole&) = delete;
    DevConsole(DevConsole&&) = delete;
    DevConsole& operator=(DevConsole&&) = delete;

    void attach_log_sink() noexcept;
    void detach_log_sink() noexcept;
    [[nodiscard]] bool log_sink_attached() const noexcept { return sink_attached_; }

    void toggle() noexcept { open_ = !open_; }
    void set_open(bool open) noexcept { open_ = open; }
    [[nodiscard]] bool is_open() const noexcept { return open_; }

    void append_text(StrView utf8);
    void backspace();
    void handle_scancode(u32 scancode);
    Str submit();
    void history_prev();
    void history_next();
    void set_input_line(StrView text);
    [[nodiscard]] StrView input_line() const noexcept { return input_; }

    void register_command(Str name, Str help, DevCommandHandler handler);
    Str execute(StrView command_line);
    [[nodiscard]] Str autocomplete(StrView prefix) const;

    void append_line(StrView text, core::LogLevel level = core::LogLevel::Info, StrView channel = "console");
    void clear_logs();
    void set_log_filter_text(StrView filter);
    [[nodiscard]] StrView log_filter_text() const noexcept { return log_filter_; }
    [[nodiscard]] std::vector<DevConsoleLogEntry> snapshot_logs(usize max_lines = kMaxLogLines) const;
    [[nodiscard]] usize log_count() const;

    void draw(sim::RenderFrameOutput& frame, u32 width, u32 height);
    void reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    struct CommandEntry {
        Str name;
        Str help;
        DevCommandHandler handler;
    };

    static void log_sink_callback(const core::LogRecord& record, void* user_data);
    void push_log_entry(u64 seq, core::LogLevel level, StrView channel, StrView message);
    [[nodiscard]] bool matches_filter_locked(const DevConsoleLogEntry& entry) const noexcept;
    [[nodiscard]] Str format_help() const;
    void push_history(const Str& command);

    mutable std::mutex log_mtx_;
    std::array<DevConsoleLogEntry, kMaxLogLines> logs_{};
    usize log_head_ = 0u;
    usize log_count_ = 0u;
    u64 local_sequence_ = 0u;
    Str log_filter_;

    std::vector<CommandEntry> commands_;
    std::vector<Str> history_;
    usize history_cursor_ = 0u;
    Str input_;
    bool open_ = false;
    bool sink_attached_ = false;
    usize lent_quad_count_ = 0u;
    usize lent_label_count_ = 0u;
    bool lent_ = false;
};

} // namespace client
