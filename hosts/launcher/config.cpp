#include "config.hpp"

#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>

#include <charconv>
#include <filesystem>
#include <fstream>
#include <string>

namespace launcher {
namespace {

using namespace core;

[[nodiscard]] Opt<i32> ParseI32(StrView s) noexcept {
    i32 val = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return val;
}

[[nodiscard]] Opt<u32> ParseU32(StrView s) noexcept {
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return val;
}

void ReadStringArray(const toml::Table& tbl, StrView key, std::vector<Str>& out) {
    const auto* arr = tbl.GetArray(key);
    if (arr == nullptr) return;
    out.clear();
    for (const auto& v : *arr) {
        if (const auto s = v.AsString(); s.has_value() && !s->empty()) {
            out.emplace_back(*s);
        }
    }
}

void WriteStringArray(toml::Table& tbl, StrView key, const std::vector<Str>& vals) {
    toml::Array arr{};
    arr.reserve(vals.size());
    for (const auto& s : vals) {
        arr.push_back(toml::Value{s});
    }
    tbl.Set(key, toml::Value{std::move(arr)});
}

[[nodiscard]] Expected<bool, Str> TryApplyIntFlag(StrView flag, StrView val, LauncherConfig& cfg) {
    i32* dst = nullptr;
    if (flag == "--dragon-tier") {
        dst = &cfg.dragon_tier;
    } else if (flag == "--party-limit") {
        dst = &cfg.party_limit;
    } else if (flag == "--encounter-rate") {
        dst = &cfg.encounter_rate;
    } else if (flag == "--exp-mult") {
        dst = &cfg.exp_mult;
    } else if (flag == "--currency-mult") {
        dst = &cfg.currency_mult;
    } else {
        return false;
    }
    const auto parsed = ParseI32(val);
    if (!parsed) return std::unexpected(Str{"invalid integer for "} + Str{flag} + ": " + Str{val});
    *dst = *parsed;
    return true;
}

[[nodiscard]] Expected<void, Str> ApplyValueFlag(StrView flag, StrView val, LauncherConfig& cfg,
                                                 LauncherCliMeta& meta) {
    const auto int_res = TryApplyIntFlag(flag, val, cfg);
    if (!int_res) return std::unexpected(int_res.error());
    if (*int_res) return {};
    if (flag == "--config") {
        meta.config_path = Str{val};
    } else if (flag == "--client") {
        meta.client_path = Str{val};
    } else if (flag == "--disc") {
        cfg.disc = Str{val};
    } else if (flag == "--save-dir") {
        cfg.save_dir = Str{val};
    } else if (flag == "--renderer") {
        cfg.renderer = Str{val};
    } else if (flag == "--preset") {
        cfg.preset = Str{val};
    } else if (flag == "--difficulty") {
        cfg.difficulty = Str{val};
    } else if (flag == "--vsync") {
        cfg.vsync = Str{val};
    } else if (flag == "--ui-backend") {
        cfg.ui_backend = Str{val};
    } else if (flag == "--fps") {
        const auto parsed = ParseU32(val);
        if (!parsed) return std::unexpected(Str{"invalid integer for --fps: "} + Str{val});
        cfg.fps = *parsed;
    } else if (flag == "--scale") {
        const auto parsed = ParseU32(val);
        if (!parsed) return std::unexpected(Str{"invalid integer for --scale: "} + Str{val});
        cfg.scale = *parsed;
    } else if (flag == "--pack") {
        cfg.packs.emplace_back(val);
    } else if (flag == "--mod") {
        cfg.mods.emplace_back(val);
    } else if (flag == "--provider") {
        cfg.providers.emplace_back(val);
    } else {
        return std::unexpected(Str{"unknown launcher flag: "} + Str{flag});
    }
    return {};
}

[[nodiscard]] bool ApplyBoolFlag(StrView flag, LauncherConfig& cfg, LauncherCliMeta& meta) noexcept {
    if (flag == "--widescreen") {
        cfg.widescreen = true;
    } else if (flag == "--fullscreen") {
        cfg.fullscreen = true;
        cfg.windowed = false;
    } else if (flag == "--windowed") {
        cfg.windowed = true;
        cfg.fullscreen = false;
    } else if (flag == "--mute") {
        cfg.mute = true;
    } else if (flag == "--vanilla") {
        cfg.vanilla = true;
    } else if (flag == "--auto-battle") {
        cfg.auto_battle = true;
    } else if (flag == "--no-autosave") {
        cfg.no_autosave = true;
    } else if (flag == "--save-config") {
        meta.save_config = true;
    } else if (flag == "--print-command") {
        meta.print_command = true;
    } else if (flag == "--help" || flag == "-h") {
        meta.show_help = true;
    } else if (flag == "--version" || flag == "-V") {
        meta.show_version = true;
    } else {
        return false;
    }
    return true;
}

void LoadConfigGameplayFields(const toml::Table& t, LauncherConfig& cfg) {
    if (auto n = t.GetI64("dragon_tier")) cfg.dragon_tier = static_cast<i32>(*n);
    if (auto n = t.GetI64("party_limit")) cfg.party_limit = static_cast<i32>(*n);
    if (auto n = t.GetI64("encounter_rate")) cfg.encounter_rate = static_cast<i32>(*n);
    if (auto n = t.GetI64("exp_mult")) cfg.exp_mult = static_cast<i32>(*n);
    if (auto n = t.GetI64("currency_mult")) cfg.currency_mult = static_cast<i32>(*n);
    if (auto b = t.GetBool("vanilla")) cfg.vanilla = *b;
    if (auto b = t.GetBool("auto_battle")) cfg.auto_battle = *b;
    if (auto b = t.GetBool("no_autosave")) cfg.no_autosave = *b;
}

void AppendClientToggleArgs(const LauncherConfig& cfg, std::vector<Str>& args) {
    if (cfg.widescreen) {
        args.emplace_back("--widescreen");
        args.emplace_back("on");
    }
    if (cfg.fullscreen) args.emplace_back("--fullscreen");
    if (cfg.windowed) args.emplace_back("--windowed");
    if (cfg.mute) args.emplace_back("--mute");
    if (cfg.vanilla) args.emplace_back("--vanilla");
    if (cfg.auto_battle) args.emplace_back("--auto-battle");
    if (cfg.no_autosave) args.emplace_back("--no-autosave");
}

} // namespace

core::Expected<LauncherConfig, core::Str> LoadLauncherConfig(core::StrView path) {
    std::ifstream in(core::PathFromUtf8(path), std::ios::binary);
    if (!in.good()) {
        return std::unexpected(Str{"cannot open launcher config: "} + Str{path});
    }
    Str text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto parsed = toml::ParseText(text);
    if (!parsed) return std::unexpected(parsed.error());

    LauncherConfig cfg{};
    const toml::Table& t = *parsed;
    if (auto s = t.GetString("disc")) cfg.disc = Str{*s};
    if (auto s = t.GetString("save_dir")) cfg.save_dir = Str{*s};
    if (auto s = t.GetString("renderer")) cfg.renderer = Str{*s};
    if (auto s = t.GetString("preset")) cfg.preset = Str{*s};
    if (auto s = t.GetString("difficulty")) cfg.difficulty = Str{*s};
    if (auto s = t.GetString("vsync")) cfg.vsync = Str{*s};
    if (auto s = t.GetString("ui_backend")) cfg.ui_backend = Str{*s};
    if (auto n = t.GetI64("fps"); n && *n > 0) cfg.fps = static_cast<u32>(*n);
    if (auto n = t.GetI64("scale"); n && *n >= 0) cfg.scale = static_cast<u32>(*n);
    if (auto b = t.GetBool("widescreen")) cfg.widescreen = *b;
    if (auto b = t.GetBool("fullscreen")) cfg.fullscreen = *b;
    if (auto b = t.GetBool("windowed")) cfg.windowed = *b;
    if (auto b = t.GetBool("mute")) cfg.mute = *b;
    LoadConfigGameplayFields(t, cfg);
    if (const toml::Table* updates = t.GetTable("updates"); updates != nullptr) {
        if (auto s = updates->GetString("channel"); s && !s->empty()) {
            cfg.update_channel = Str{*s};
        } else if (auto alt = updates->GetString("update_channel"); alt && !alt->empty()) {
            cfg.update_channel = Str{*alt};
        }
        if (auto s = updates->GetString("skip_version")) cfg.skip_version = Str{*s};
        if (auto b = updates->GetBool("check_automatically")) {
            cfg.check_updates_automatically = *b;
        } else if (auto alt = updates->GetBool("check_updates_automatically")) {
            cfg.check_updates_automatically = *alt;
        }
        if (auto b = updates->GetBool("offline_mode")) cfg.offline_mode = *b;
    }
    ReadStringArray(t, "packs", cfg.packs);
    ReadStringArray(t, "mods", cfg.mods);
    ReadStringArray(t, "providers", cfg.providers);
    return cfg;
}

core::Expected<void, core::Str> SaveLauncherConfig(core::StrView path, const LauncherConfig& cfg) {
    toml::Table t{};
    t.Set("disc", toml::Value{cfg.disc});
    t.Set("save_dir", toml::Value{cfg.save_dir});
    t.Set("renderer", toml::Value{cfg.renderer});
    t.Set("preset", toml::Value{cfg.preset});
    t.Set("difficulty", toml::Value{cfg.difficulty});
    t.Set("vsync", toml::Value{cfg.vsync});
    t.Set("ui_backend", toml::Value{cfg.ui_backend});
    t.Set("dragon_tier", toml::Value{static_cast<i64>(cfg.dragon_tier)});
    t.Set("party_limit", toml::Value{static_cast<i64>(cfg.party_limit)});
    t.Set("encounter_rate", toml::Value{static_cast<i64>(cfg.encounter_rate)});
    t.Set("exp_mult", toml::Value{static_cast<i64>(cfg.exp_mult)});
    t.Set("currency_mult", toml::Value{static_cast<i64>(cfg.currency_mult)});
    t.Set("fps", toml::Value{static_cast<i64>(cfg.fps)});
    t.Set("scale", toml::Value{static_cast<i64>(cfg.scale)});
    t.Set("widescreen", toml::Value{cfg.widescreen});
    t.Set("fullscreen", toml::Value{cfg.fullscreen});
    t.Set("windowed", toml::Value{cfg.windowed});
    t.Set("mute", toml::Value{cfg.mute});
    t.Set("vanilla", toml::Value{cfg.vanilla});
    t.Set("auto_battle", toml::Value{cfg.auto_battle});
    t.Set("no_autosave", toml::Value{cfg.no_autosave});
    WriteStringArray(t, "packs", cfg.packs);
    WriteStringArray(t, "mods", cfg.mods);
    WriteStringArray(t, "providers", cfg.providers);
    toml::Table& updates = t.EnsureTable("updates");
    updates.Set("channel", toml::Value{cfg.update_channel});
    updates.Set("skip_version", toml::Value{cfg.skip_version});
    updates.Set("check_automatically", toml::Value{cfg.check_updates_automatically});
    updates.Set("offline_mode", toml::Value{cfg.offline_mode});

    std::ofstream out(core::PathFromUtf8(path), std::ios::binary | std::ios::trunc);
    if (!out.good()) return std::unexpected(Str{"cannot write launcher config: "} + Str{path});
    const Str serialized = toml::Serialize(t);
    out.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
    if (!out.good()) return std::unexpected(Str{"failed writing launcher config: "} + Str{path});
    return {};
}

bool ValidateDiscSource(core::StrView path) noexcept {
    if (path.empty()) return false;
    std::error_code ec;
    const std::filesystem::path p = core::PathFromUtf8(path);
    if (!std::filesystem::exists(p, ec)) return false;
    if (std::filesystem::is_directory(p, ec)) return true;
    std::string ext = p.extension().string();
    for (char& ch : ext) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return ext == ".cue" || ext == ".bin" || ext == ".iso" || ext == ".img";
}

std::vector<core::Str> BuildClientArgs(const LauncherConfig& cfg, core::StrView client_path) {
    std::vector<Str> args{};
    args.emplace_back(client_path);
    const auto push_kv = [&](StrView flag, StrView val) {
        if (val.empty()) return;
        args.emplace_back(flag);
        args.emplace_back(val);
    };
    push_kv("--disc", cfg.disc);
    push_kv("--save-dir", cfg.save_dir);
    push_kv("--renderer", cfg.renderer);
    push_kv("--preset", cfg.preset);
    push_kv("--difficulty", cfg.difficulty);
    if (!cfg.vsync.empty() && cfg.vsync != "adaptive") push_kv("--vsync", cfg.vsync);
    if (!cfg.ui_backend.empty() && cfg.ui_backend != "overlay") push_kv("--ui-backend", cfg.ui_backend);
    if (cfg.dragon_tier >= 0) push_kv("--dragon-tier", std::to_string(cfg.dragon_tier));
    if (cfg.party_limit >= 0) push_kv("--party-limit", std::to_string(cfg.party_limit));
    if (cfg.encounter_rate >= 0) push_kv("--encounter-rate", std::to_string(cfg.encounter_rate));
    if (cfg.exp_mult >= 0) push_kv("--exp-mult", std::to_string(cfg.exp_mult));
    if (cfg.currency_mult >= 0) push_kv("--currency-mult", std::to_string(cfg.currency_mult));
    constexpr u32 kDefaultLauncherFps = 60u;
    constexpr u32 kMaxInternalResScale = 8u;
    if (cfg.fps > 0u && cfg.fps != kDefaultLauncherFps) push_kv("--fps", std::to_string(cfg.fps));
    if (cfg.scale > 0u) {
        const u32 clamped = cfg.scale > kMaxInternalResScale ? kMaxInternalResScale : cfg.scale;
        push_kv("--internal-res", std::to_string(clamped));
        push_kv("--scale", "integer");
    }
    AppendClientToggleArgs(cfg, args);
    for (const auto& p : cfg.packs) push_kv("--pack", p);
    for (const auto& m : cfg.mods) push_kv("--mod", m);
    for (const auto& pr : cfg.providers) push_kv("--provider", pr);
    return args;
}

core::Expected<void, core::Str> ParseLauncherCli(int argc, char** argv, LauncherConfig& cfg, LauncherCliMeta& meta) {
    for (int i = 1; i < argc; ++i) {
        const StrView arg = argv[i];
        if (ApplyBoolFlag(arg, cfg, meta)) continue;
        if (!arg.empty() && arg.front() != '-') {
            cfg.disc = Str{arg};
            continue;
        }
        StrView flag = arg;
        StrView val{};
        if (const usize eq = arg.find('='); eq != StrView::npos) {
            flag = arg.substr(0u, eq);
            val = arg.substr(eq + 1u);
        } else if (i + 1 < argc) {
            val = argv[++i];
        } else {
            return std::unexpected(Str{"missing value for flag: "} + Str{flag});
        }
        if (auto res = ApplyValueFlag(flag, val, cfg, meta); !res) return res;
    }
    return {};
}

LauncherUpdateDecision ResolveLauncherUpdateDecision(const LauncherConfig& cfg, bool has_pending_update,
                                                     core::StrView available_version) noexcept {
    if (cfg.offline_mode || cfg.vanilla) return LauncherUpdateDecision::LaunchDirectly;
    if (has_pending_update) return LauncherUpdateDecision::ApplyPendingOnLaunch;
    if (!cfg.skip_version.empty() && cfg.skip_version == available_version) {
        return LauncherUpdateDecision::SkipVersionMatched;
    }
    if (!cfg.check_updates_automatically) return LauncherUpdateDecision::LaunchDirectly;
    return LauncherUpdateDecision::CheckOnline;
}

} // namespace launcher
