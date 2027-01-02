#pragma once

// Game-agnostic developer command and panel registry. Owns command descriptors
// (name, category, usage, summary, JSON args schema, source, mutation flag),
// runtime command/panel registration for mods and scripts, built-in `help`,
// `panels`, `register_command`, `unregister_command`, `register_panel`, and
// `unregister_panel` introspection, and a structured JSON reply envelope:
//   {"ok":bool,"command":"...","message":"...","data":{...},"error":"..."}
// Plain-text replies stay byte-identical when `--json` is omitted.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <vector>

namespace sim {

struct DevCommandDesc {
    core::Str name{};
    core::Str category{};
    core::Str usage{};
    core::Str summary{};
    core::Str args_schema{}; // optional JSON schema text; validated on registration
    core::Str source = "builtin";
    bool mutates_state = false;
};

struct DevPanelDesc {
    core::Str id{};
    core::Str title{};
    core::Str command{}; // dev command whose reply renders this panel
    core::Str category{};
    core::Str source = "builtin";
};

struct DevCommandResult {
    bool ok = true;
    core::Str message;   // plain-text reply returned when `--json` is omitted
    core::Str data_json; // JSON object text; empty renders as {}
    core::Str error;     // short failure reason when ok == false

    [[nodiscard]] static DevCommandResult Ok(core::Str message, core::Str data_json = {});
    [[nodiscard]] static DevCommandResult Err(core::StrView error);
    // Wraps a legacy "ok: ..." / "err: ..." reply, deriving ok and error from the prefix.
    [[nodiscard]] static DevCommandResult FromText(core::Str text);
};

struct DevCommandContext {
    struct TextOutput {
        core::MutSpan<char> buffer;
        core::Opt<core::usize> formatted_bytes{}; // Full byte count if the handler wrote into the caller's buffer.
    };

    core::StrView verb;
    core::StrView args; // command arguments with every `--json` token removed
    bool json = false;
    bool include_data = true;          // Dispatch and JSON callers consume structured results.
    TextOutput* text_output = nullptr; // Only available for synchronous plain-text execution.
};

using DevCommandHandler = std::function<DevCommandResult(const DevCommandContext&)>;

// Whitespace token splitter shared by registry callers; honours "double quoted" arguments.
[[nodiscard]] core::StrView NextDevArg(core::StrView& rest) noexcept;
// Builds the JSON reply envelope for one command result.
[[nodiscard]] core::Str FormatDevEnvelope(core::StrView command, const DevCommandResult& result);
// Parses a JSON reply envelope back into a result (used when forwarding across a text ABI).
[[nodiscard]] core::Opt<DevCommandResult> ParseDevEnvelope(core::StrView json);

class DevCommandRegistry {
public:
    static constexpr core::usize kMaxCommands = 512u;
    static constexpr core::usize kMaxPanels = 256u;
    static constexpr core::usize kMaxNameBytes = 48u;
    static constexpr core::u32 kMaxAliasDepth = 8u;

    DevCommandRegistry();
    DevCommandRegistry(const DevCommandRegistry&) = delete;
    DevCommandRegistry& operator=(const DevCommandRegistry&) = delete;
    DevCommandRegistry(DevCommandRegistry&&) = delete;
    DevCommandRegistry& operator=(DevCommandRegistry&&) = delete;
    ~DevCommandRegistry() = default;

    // Fails on an invalid or duplicate name, an invalid args schema, or a full registry.
    [[nodiscard]] bool RegisterCommand(DevCommandDesc desc, DevCommandHandler handler);
    // Registers a macro whose expansion runs one or more `;`-separated commands; `$@` expands to call args.
    [[nodiscard]] bool RegisterAlias(DevCommandDesc desc, core::Str expansion);
    // Core introspection built-ins (help, panels, register_*, unregister_*) can never be removed.
    bool UnregisterCommand(core::StrView name);
    // Replaces an existing panel with the same id.
    [[nodiscard]] bool RegisterPanel(DevPanelDesc desc);
    bool UnregisterPanel(core::StrView id);

    [[nodiscard]] const DevCommandDesc* FindCommand(core::StrView name) const noexcept;
    [[nodiscard]] const DevPanelDesc* FindPanel(core::StrView id) const noexcept;
    [[nodiscard]] std::vector<const DevCommandDesc*> Commands() const;
    [[nodiscard]] const std::vector<DevPanelDesc>& Panels() const noexcept { return m_panels; }
    [[nodiscard]] core::usize CommandCount() const noexcept { return m_commands.size(); }

    [[nodiscard]] core::Str HelpText(core::StrView verb = {}) const;
    [[nodiscard]] core::Str ListCommandsJson(core::StrView verb = {}) const;
    [[nodiscard]] core::Str ListPanelsJson() const;

    // Used when no command matches; the default replies "err: unknown command '<verb>'".
    void SetFallback(DevCommandHandler handler) { m_fallback = std::move(handler); }

    [[nodiscard]] DevCommandResult Dispatch(core::StrView command_line);
    // Plain-text reply, or the JSON envelope when the line carries `--json`.
    [[nodiscard]] core::Str Execute(core::StrView command_line);
    // Executes once and always terminates a nonempty buffer. Returns the required bytes excluding the terminator.
    [[nodiscard]] core::usize ExecuteInto(core::StrView command_line, core::MutSpan<char> buffer);
    // Always the JSON envelope.
    [[nodiscard]] core::Str ExecuteJson(core::StrView command_line);

private:
    struct Entry {
        DevCommandDesc desc;
        DevCommandHandler handler;
    };

    [[nodiscard]] Entry* Find(core::StrView name) noexcept;
    [[nodiscard]] DevCommandResult Invoke(const DevCommandContext& ctx);
    [[nodiscard]] core::Str ExecuteLine(core::StrView command_line, DevCommandContext::TextOutput* output);
    void RegisterBuiltins();
    [[nodiscard]] DevCommandResult RunAlias(core::StrView expansion, core::StrView args);
    [[nodiscard]] DevCommandResult HandleRegisterCommand(core::StrView args);
    [[nodiscard]] DevCommandResult HandleRegisterPanel(core::StrView args);

    std::vector<Entry> m_commands;
    std::vector<DevPanelDesc> m_panels;
    DevCommandHandler m_fallback;
    core::u32 m_alias_depth = 0u;
};

} // namespace sim
