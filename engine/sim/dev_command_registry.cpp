#include "engine/sim/dev_command_registry.hpp"

#include <engine/core/json/json.hpp>

#include <algorithm>
#include <variant>

namespace sim {
namespace {

using core::Str;
using core::StrView;
using core::usize;

constexpr StrView kJsonFlag = "--json";
constexpr StrView kAliasArgsToken = "$@";

[[nodiscard]] StrView ConsumeToken(StrView& input) noexcept {
    usize i = 0u;
    while (i < input.size() && core::IsAsciiSpace(input[i])) ++i;
    input.remove_prefix(i);
    usize j = 0u;
    while (j < input.size() && !core::IsAsciiSpace(input[j])) ++j;
    const StrView out = input.substr(0u, j);
    input.remove_prefix(j);
    return out;
}

[[nodiscard]] bool IsValidName(StrView name) noexcept {
    if (name.empty() || name.size() > DevCommandRegistry::kMaxNameBytes) return false;
    const auto valid_char = [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == ':' || ch == '-';
    };
    const char first = name.front();
    return ((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9')) && std::ranges::all_of(name, valid_char);
}

[[nodiscard]] bool IsCoreBuiltin(StrView name) noexcept {
    return name == "help" || name == "panels" || name == "register_command" || name == "unregister_command" ||
           name == "register_panel" || name == "unregister_panel";
}

struct ParsedLine {
    Str stripped;
    bool json = false;

    [[nodiscard]] DevCommandContext Context(StrView original) const {
        StrView rest = json ? StrView{stripped} : original;
        const StrView verb = ConsumeToken(rest);
        return {.verb = verb, .args = core::TrimAscii(rest), .json = json};
    }
};

// Removes every standalone `--json` token while preserving the raw spacing and quoting of the rest.
[[nodiscard]] ParsedLine StripJsonFlag(StrView line) {
    ParsedLine out{};
    if (!line.contains(kJsonFlag)) return out;
    out.stripped.reserve(line.size());
    StrView rest = line;
    while (!rest.empty()) {
        usize blank = 0u;
        while (blank < rest.size() && core::IsAsciiSpace(rest[blank])) ++blank;
        const StrView lead = rest.substr(0u, blank);
        rest.remove_prefix(blank);
        const StrView tok = ConsumeToken(rest);
        if (tok == kJsonFlag) {
            out.json = true;
            continue;
        }
        out.stripped.append(lead);
        out.stripped.append(tok);
    }
    return out;
}

void WriteValue(core::json::Writer& w, const core::json::Value& value);

struct ValueWriter {
    core::json::Writer& w;

    void operator()(std::monostate) const { w.NullValue(); }
    void operator()(bool v) const { w.value(v); }
    void operator()(core::i64 v) const { w.value(v); }
    void operator()(core::u64 v) const { w.value(v); }
    void operator()(core::f64 v) const { w.value(v); }
    void operator()(const Str& v) const { w.value(StrView{v}); }
    void operator()(const core::json::Value::Array& arr) const {
        w.BeginArray();
        for (const auto& item : arr) WriteValue(w, item);
        w.EndArray();
    }
    void operator()(const core::json::Value::Object& obj) const {
        w.BeginObject();
        for (const auto& [key, value] : obj) {
            w.Key(key);
            WriteValue(w, value);
        }
        w.EndObject();
    }
};

void WriteValue(core::json::Writer& w, const core::json::Value& value) {
    std::visit(ValueWriter{w}, value.data);
}

void WriteSchema(core::json::Writer& w, StrView schema) {
    if (schema.empty()) {
        w.NullValue();
    } else {
        w.RawJson(schema);
    }
}

void WriteCommandDesc(core::json::Writer& w, const DevCommandDesc& desc) {
    w.BeginObject();
    w.Key("name").value(StrView{desc.name});
    w.Key("category").value(StrView{desc.category});
    w.Key("usage").value(StrView{desc.usage});
    w.Key("summary").value(StrView{desc.summary});
    w.Key("args_schema");
    WriteSchema(w, desc.args_schema);
    w.Key("source").value(StrView{desc.source});
    w.Key("mutates_state").value(desc.mutates_state);
    w.EndObject();
}

[[nodiscard]] Str ExpandAliasArgs(StrView part, StrView args) {
    Str out{part};
    const usize pos = out.find(kAliasArgsToken);
    if (pos != Str::npos) out.replace(pos, kAliasArgsToken.size(), args);
    return out;
}

[[nodiscard]] StrView StripQuotes(StrView text) noexcept {
    text = core::TrimAscii(text);
    const bool quoted = text.size() >= 2u && text.front() == '"' && text.back() == '"';
    return quoted ? text.substr(1u, text.size() - 2u) : text;
}

} // namespace

DevCommandResult DevCommandResult::Ok(Str message, Str data_json) {
    return DevCommandResult{.ok = true, .message = std::move(message), .data_json = std::move(data_json), .error = {}};
}

DevCommandResult DevCommandResult::Err(StrView error) {
    return DevCommandResult{.ok = false, .message = "err: " + Str{error}, .data_json = {}, .error = Str{error}};
}

DevCommandResult DevCommandResult::FromText(Str text) {
    DevCommandResult out{};
    constexpr StrView kErrorPrefix = "err";
    out.ok = !StrView{text}.starts_with(kErrorPrefix);
    if (!out.ok) {
        StrView reason = text;
        reason.remove_prefix(kErrorPrefix.size());
        if (reason.starts_with(':')) reason.remove_prefix(1u);
        out.error = Str{core::TrimAscii(reason)};
    }
    out.message = std::move(text);
    return out;
}

StrView NextDevArg(StrView& rest) noexcept {
    while (!rest.empty() && core::IsAsciiSpace(rest.front())) rest.remove_prefix(1u);
    if (rest.empty() || rest.front() != '"') return ConsumeToken(rest);
    const usize close = rest.find('"', 1u);
    if (close == StrView::npos) {
        const StrView tok = rest.substr(1u);
        rest = {};
        return tok;
    }
    const StrView tok = rest.substr(1u, close - 1u);
    rest.remove_prefix(close + 1u);
    return tok;
}

Str FormatDevEnvelope(StrView command, const DevCommandResult& result) {
    core::json::Writer w{result.message.size() + result.data_json.size() + core::json::kDefaultReserveBytes};
    w.BeginObject();
    w.Key("ok").value(result.ok);
    w.Key("command").value(command);
    w.Key("message").value(StrView{result.message});
    w.Key("data").RawJson(result.data_json.empty() ? StrView{"{}"} : StrView{result.data_json});
    w.Key("error").value(StrView{result.error});
    w.EndObject();
    return w.Take();
}

core::Opt<DevCommandResult> ParseDevEnvelope(StrView json) {
    if (!core::TrimAscii(json).starts_with('{')) return {};
    auto parsed = core::json::ParseText(json);
    if (!parsed || !parsed->IsObject()) return {};
    const auto* ok = parsed->find("ok");
    if (ok == nullptr || !ok->IsBool()) return {};
    DevCommandResult out{};
    out.ok = ok->AsBool().value_or(false);
    if (const auto* msg = parsed->find("message"); msg != nullptr) out.message = Str{msg->AsString().value_or("")};
    if (const auto* err = parsed->find("error"); err != nullptr) out.error = Str{err->AsString().value_or("")};
    if (const auto* data = parsed->find("data"); data != nullptr && !data->IsNull()) {
        core::json::Writer w{};
        WriteValue(w, *data);
        out.data_json = w.Take();
    }
    return out;
}

DevCommandRegistry::DevCommandRegistry() {
    RegisterBuiltins();
}

DevCommandRegistry::Entry* DevCommandRegistry::Find(StrView name) noexcept {
    Entry* found = nullptr;
    for (usize i = 0u; i < m_commands.size() && found == nullptr; ++i) {
        if (m_commands[i].desc.name == name) found = &m_commands[i];
    }
    return found;
}

const DevCommandDesc* DevCommandRegistry::FindCommand(StrView name) const noexcept {
    const DevCommandDesc* found = nullptr;
    for (usize i = 0u; i < m_commands.size() && found == nullptr; ++i) {
        if (m_commands[i].desc.name == name) found = &m_commands[i].desc;
    }
    return found;
}

const DevPanelDesc* DevCommandRegistry::FindPanel(StrView id) const noexcept {
    const DevPanelDesc* found = nullptr;
    for (usize i = 0u; i < m_panels.size() && found == nullptr; ++i) {
        if (m_panels[i].id == id) found = &m_panels[i];
    }
    return found;
}

std::vector<const DevCommandDesc*> DevCommandRegistry::Commands() const {
    std::vector<const DevCommandDesc*> out(m_commands.size());
    for (usize i = 0u; i < m_commands.size(); ++i) out[i] = &m_commands[i].desc;
    return out;
}

bool DevCommandRegistry::RegisterCommand(DevCommandDesc desc, DevCommandHandler handler) {
    if (!handler || !IsValidName(desc.name) || Find(desc.name) != nullptr || m_commands.size() >= kMaxCommands) {
        return false;
    }
    if (!desc.args_schema.empty()) {
        const auto schema = core::json::ParseText(desc.args_schema);
        if (!schema || !schema->IsObject()) return false;
    }
    if (desc.usage.empty()) desc.usage = desc.name;
    m_commands.push_back(Entry{.desc = std::move(desc), .handler = std::move(handler)});
    return true;
}

bool DevCommandRegistry::RegisterAlias(DevCommandDesc desc, Str expansion) {
    if (core::TrimAscii(expansion).empty()) return false;
    if (desc.summary.empty()) desc.summary = "alias: " + expansion;
    if (desc.category.empty()) desc.category = "alias";
    desc.mutates_state = true;
    return RegisterCommand(std::move(desc), [this, expansion = std::move(expansion)](const DevCommandContext& ctx) {
        return RunAlias(expansion, ctx.args);
    });
}

bool DevCommandRegistry::UnregisterCommand(StrView name) {
    if (IsCoreBuiltin(name)) return false;
    return std::erase_if(m_commands, [name](const Entry& e) { return e.desc.name == name; }) > 0u;
}

bool DevCommandRegistry::RegisterPanel(DevPanelDesc desc) {
    if (!IsValidName(desc.id) || core::TrimAscii(desc.command).empty()) return false;
    if (desc.title.empty()) desc.title = desc.id;
    for (DevPanelDesc& existing : m_panels) {
        if (existing.id == desc.id) {
            existing = std::move(desc);
            return true;
        }
    }
    if (m_panels.size() >= kMaxPanels) return false;
    m_panels.push_back(std::move(desc));
    return true;
}

bool DevCommandRegistry::UnregisterPanel(StrView id) {
    const auto old_end = m_panels.end();
    const auto new_end = std::remove_if(m_panels.begin(), old_end, [&](const DevPanelDesc& p) { return p.id == id; });
    const bool removed = new_end != old_end;
    m_panels.erase(new_end, old_end);
    return removed;
}

Str DevCommandRegistry::HelpText(StrView verb) const {
    if (!verb.empty()) {
        const DevCommandDesc* desc = FindCommand(verb);
        if (desc == nullptr) return "err: unknown command '" + Str{verb} + "'";
        return "usage: " + desc->usage + (desc->summary.empty() ? Str{} : " ; " + desc->summary);
    }
    Str out = "commands:";
    for (const Entry& e : m_commands) {
        out.push_back(' ');
        out.append(e.desc.name);
    }
    return out;
}

Str DevCommandRegistry::ListCommandsJson(StrView verb) const {
    core::json::Writer w{m_commands.size() * core::json::kDefaultReserveBytes};
    w.BeginObject();
    w.Key("commands").BeginArray();
    for (const Entry& e : m_commands) {
        if (verb.empty() || e.desc.name == verb) WriteCommandDesc(w, e.desc);
    }
    w.EndArray();
    w.EndObject();
    return w.Take();
}

Str DevCommandRegistry::ListPanelsJson() const {
    core::json::Writer w{m_panels.size() * core::json::kDefaultReserveBytes};
    w.BeginObject().Key("panels").BeginArray();
    for (const DevPanelDesc& p : m_panels) {
        const std::pair<StrView, StrView> fields[] = {
            {"id", p.id}, {"title", p.title}, {"command", p.command}, {"category", p.category}, {"source", p.source},
        };
        w.BeginObject();
        for (const auto& [k, v] : fields) w.Key(k).value(v);
        w.EndObject();
    }
    w.EndArray().EndObject();
    return w.Take();
}

DevCommandResult DevCommandRegistry::RunAlias(StrView expansion, StrView args) {
    if (m_alias_depth >= kMaxAliasDepth) return DevCommandResult::Err("alias recursion limit reached");
    ++m_alias_depth;
    DevCommandResult out = DevCommandResult::Ok({});
    core::json::Writer steps{};
    steps.BeginObject();
    steps.Key("steps").BeginArray();
    StrView rest = expansion;
    while (!rest.empty()) {
        const usize semi = rest.find(';');
        const StrView part = core::TrimAscii(rest.substr(0u, semi));
        rest = semi == StrView::npos ? StrView{} : rest.substr(semi + 1u);
        if (part.empty()) continue;
        const Str line = ExpandAliasArgs(part, core::TrimAscii(args));
        const DevCommandResult step = Dispatch(line);
        steps.RawJson(FormatDevEnvelope(NextDevArg(StrView{line} = line), step));
        if (!out.message.empty()) out.message.append("; ");
        out.message.append(step.message);
        if (!step.ok && out.ok) {
            out.ok = false;
            out.error = step.error;
        }
    }
    steps.EndArray();
    steps.EndObject();
    out.data_json = steps.Take();
    --m_alias_depth;
    return out;
}

DevCommandResult DevCommandRegistry::HandleRegisterCommand(StrView args) {
    StrView rest = args;
    const StrView name = NextDevArg(rest);
    const StrView expansion = StripQuotes(rest);
    if (name.empty() || expansion.empty()) return DevCommandResult::Err("usage register_command <name> <expansion>");
    DevCommandDesc desc{.name = Str{name}, .category = "script", .usage = Str{name}, .source = "script"};
    if (!RegisterAlias(std::move(desc), Str{expansion})) {
        return DevCommandResult::Err("register_command rejected '" + Str{name} + "'");
    }
    core::json::Writer w{};
    w.BeginObject().Key("name").value(name).Key("expansion").value(expansion).EndObject();
    return DevCommandResult::Ok("ok: register_command name=" + Str{name}, w.Take());
}

DevCommandResult DevCommandRegistry::HandleRegisterPanel(StrView args) {
    StrView rest = args;
    const StrView id = NextDevArg(rest);
    const StrView title = NextDevArg(rest);
    const StrView command = StripQuotes(rest);
    if (id.empty() || title.empty() || command.empty()) {
        return DevCommandResult::Err("usage register_panel <id> <title> <command>");
    }
    DevPanelDesc desc{
        .id = Str{id}, .title = Str{title}, .command = Str{command}, .category = "script", .source = "script"};
    if (!RegisterPanel(std::move(desc))) return DevCommandResult::Err("register_panel rejected '" + Str{id} + "'");
    return DevCommandResult::Ok("ok: register_panel id=" + Str{id}, ListPanelsJson());
}

void DevCommandRegistry::RegisterBuiltins() {
    const auto add = [this](DevCommandDesc desc, DevCommandHandler handler) {
        (void)RegisterCommand(std::move(desc), std::move(handler));
    };
    add({.name = "help",
         .category = "introspection",
         .usage = "help [verb] [--json]",
         .summary = "list commands or describe one command"},
        [this](const DevCommandContext& ctx) {
            StrView rest = ctx.args;
            const StrView verb = NextDevArg(rest);
            if (!verb.empty() && FindCommand(verb) == nullptr) {
                return DevCommandResult::Err("unknown command '" + Str{verb} + "'");
            }
            return DevCommandResult::Ok(HelpText(verb), ListCommandsJson(verb));
        });
    add({.name = "panels", .category = "introspection", .usage = "panels [--json]", .summary = "list DevRoom panels"},
        [this](const DevCommandContext&) {
            Str ids = "panels:";
            for (const DevPanelDesc& p : m_panels) ids.append(" " + p.id);
            return DevCommandResult::Ok(std::move(ids), ListPanelsJson());
        });
    add({.name = "register_command",
         .category = "scripting",
         .usage = "register_command <name> <expansion>",
         .summary = "register a runtime alias; ';' separates steps and $@ expands to call args",
         .mutates_state = true},
        [this](const DevCommandContext& ctx) { return HandleRegisterCommand(ctx.args); });
    add({.name = "unregister_command",
         .category = "scripting",
         .usage = "unregister_command <name>",
         .summary = "remove a runtime alias",
         .mutates_state = true},
        [this](const DevCommandContext& ctx) {
            StrView rest = ctx.args;
            const StrView name = NextDevArg(rest);
            const DevCommandDesc* desc = FindCommand(name);
            if (desc == nullptr || desc->category == "builtin" || IsCoreBuiltin(name) || desc->source == "builtin") {
                return DevCommandResult::Err("unregister_command rejected '" + Str{name} + "'");
            }
            if (!StrView{desc->summary}.starts_with("alias: ") && desc->category != "script") {
                return DevCommandResult::Err("unregister_command only removes runtime aliases");
            }
            (void)UnregisterCommand(name);
            return DevCommandResult::Ok("ok: unregister_command name=" + Str{name});
        });
    add({.name = "register_panel",
         .category = "scripting",
         .usage = "register_panel <id> <title> <command>",
         .summary = "register a DevRoom panel rendered from a command reply",
         .mutates_state = true},
        [this](const DevCommandContext& ctx) { return HandleRegisterPanel(ctx.args); });
    add({.name = "unregister_panel",
         .category = "scripting",
         .usage = "unregister_panel <id>",
         .summary = "remove a DevRoom panel",
         .mutates_state = true},
        [this](const DevCommandContext& ctx) {
            StrView rest = ctx.args;
            const StrView id = NextDevArg(rest);
            if (!UnregisterPanel(id)) return DevCommandResult::Err("unknown panel '" + Str{id} + "'");
            return DevCommandResult::Ok("ok: unregister_panel id=" + Str{id});
        });
}

DevCommandResult DevCommandRegistry::Dispatch(StrView command_line) {
    const ParsedLine parsed = StripJsonFlag(command_line);
    return Invoke(parsed.Context(command_line));
}

DevCommandResult DevCommandRegistry::Invoke(const DevCommandContext& ctx) {
    const auto verb = ctx.verb;
    if (verb.empty()) return DevCommandResult::Err("empty command");
    if (Entry* entry = Find(verb); entry != nullptr) {
        // Copy first: a handler may register or unregister commands and reallocate m_commands.
        const DevCommandHandler handler = entry->handler;
        return handler(ctx);
    }
    if (m_fallback) {
        const DevCommandHandler fallback = m_fallback;
        return fallback(ctx);
    }
    return DevCommandResult::Err("unknown command '" + Str{verb} + "'");
}

Str DevCommandRegistry::ExecuteLine(StrView command_line, DevCommandContext::TextOutput* output) {
    const ParsedLine parsed = StripJsonFlag(command_line);
    auto ctx = parsed.Context(command_line);
    ctx.include_data = parsed.json;
    if (!parsed.json) ctx.text_output = output;
    DevCommandResult result = Invoke(ctx);
    if (!parsed.json) return std::move(result.message);
    return FormatDevEnvelope(ctx.verb, result);
}

Str DevCommandRegistry::Execute(StrView command_line) {
    return ExecuteLine(command_line, nullptr);
}

usize DevCommandRegistry::ExecuteInto(StrView command_line, core::MutSpan<char> buffer) {
    if (buffer.empty()) return Execute(command_line).size();
    // A caller may use the same storage for its command and response.
    const std::less<> before;
    const bool overlap = !command_line.empty() && before(buffer.data(), command_line.data() + command_line.size()) &&
                         before(command_line.data(), buffer.data() + buffer.size());
    DevCommandContext::TextOutput output{buffer};
    const Str result = ExecuteLine(command_line, overlap ? nullptr : &output);
    const usize bytes = output.formatted_bytes.value_or(result.size());
    const usize written = std::min(buffer.size() - 1u, bytes);
    if (!output.formatted_bytes) std::copy_n(result.data(), written, buffer.data());
    buffer[written] = '\0';
    return bytes;
}

Str DevCommandRegistry::ExecuteJson(StrView command_line) {
    const ParsedLine parsed = StripJsonFlag(command_line);
    const auto ctx = parsed.Context(command_line);
    const Str verb{ctx.verb};
    return FormatDevEnvelope(verb, Invoke(ctx));
}

} // namespace sim
