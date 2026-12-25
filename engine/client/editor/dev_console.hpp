#pragma once

// Game-agnostic developer console with bounded mutex-guarded log ring, command registry,
// command history, and translucent RenderFrameOutput drawer.

#include <engine/core/log.hpp>
#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/sim/host_bridge.hpp>

#include <array>
#include <functional>
#include <mutex>
#include <vector>

namespace client {

using core::LogLevel;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::usize;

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

    void AttachLogSink() noexcept;
    void DetachLogSink() noexcept;
    [[nodiscard]] bool LogSinkAttached() const noexcept { return m_sink_attached; }

    void Toggle() noexcept { m_open = !m_open; }
    void SetOpen(bool open) noexcept { m_open = open; }
    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }

    void AppendText(StrView utf8);
    void Backspace();
    void HandleScancode(u32 scancode);
    Str Submit();
    void HistoryPrev();
    void HistoryNext();
    void SetInputLine(StrView text);
    [[nodiscard]] StrView InputLine() const noexcept { return m_input; }

    void RegisterCommand(Str name, Str help, DevCommandHandler handler);
    Str Execute(StrView command_line);
    [[nodiscard]] Str Autocomplete(StrView prefix) const;

    void AppendLine(StrView text, core::LogLevel level = core::LogLevel::Info, StrView channel = "console");
    void ClearLogs();
    void SetLogFilterText(StrView filter);
    [[nodiscard]] StrView LogFilterText() const noexcept { return m_log_filter; }
    [[nodiscard]] std::vector<DevConsoleLogEntry> SnapshotLogs(usize max_lines = kMaxLogLines) const;
    [[nodiscard]] usize LogCount() const;

    void Draw(sim::RenderFrameOutput& frame, u32 width, u32 height);
    void Reclaim(sim::RenderFrameOutput& frame) noexcept;

private:
    struct CommandEntry {
        Str name;
        Str help;
        DevCommandHandler handler;
    };

    static void LogSinkCallback(const core::LogRecord& record, void* user_data);
    void PushLogEntry(u64 seq, core::LogLevel level, StrView channel, StrView message);
    [[nodiscard]] bool MatchesFilterLocked(const DevConsoleLogEntry& entry) const noexcept;
    [[nodiscard]] Str FormatHelp() const;
    void PushHistory(const Str& command);

    mutable std::mutex m_log_mtx;
    std::array<DevConsoleLogEntry, kMaxLogLines> m_logs{};
    usize m_log_head = 0u;
    usize m_log_count = 0u;
    u64 m_local_sequence = 0u;
    Str m_log_filter;

    std::vector<CommandEntry> m_commands;
    std::vector<Str> m_history;
    usize m_history_cursor = 0u;
    Str m_input;
    bool m_open = false;
    bool m_sink_attached = false;
    usize m_lent_quad_count = 0u;
    usize m_lent_label_count = 0u;
    bool m_lent = false;
};

} // namespace client
