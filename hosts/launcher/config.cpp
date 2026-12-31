#include "config.hpp"

#include <engine/client/updater/mod_store_service.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/platform/paths.hpp>
#include <engine/platform/process.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

namespace launcher {
namespace {

using namespace core;
namespace fs = std::filesystem;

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

[[nodiscard]] Expected<void, Str> AppendCommaIds(StrView flag, StrView raw, std::vector<Str>& dst) {
    usize pos = 0u;
    usize added = 0u;
    while (pos <= raw.size()) {
        const usize comma = raw.find(',', pos);
        const StrView token = TrimAscii(comma == StrView::npos ? raw.substr(pos) : raw.substr(pos, comma - pos));
        if (!token.empty()) {
            dst.emplace_back(token);
            ++added;
        }
        if (comma == StrView::npos) break;
        pos = comma + 1u;
    }
    if (added == 0u) {
        return std::unexpected(Str{"missing mod id for "} + Str{flag});
    }
    return {};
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

[[nodiscard]] Expected<bool, Str> TryApplyModValueFlag(StrView flag, StrView val, LauncherConfig& cfg,
                                                       LauncherCliMeta& meta) {
    if (flag == "--mods-dir") {
        cfg.mods_dir = Str{val};
    } else if (flag == "--mod-catalog" || flag == "--catalog") {
        if (val.empty()) return std::unexpected(Str{"empty URL for "} + Str{flag});
        cfg.mod_catalogs.emplace_back(val);
    } else if (flag == "--category" || flag == "--mod-category") {
        meta.mod_category = Str{val};
    } else if (flag == "--mod-install") {
        if (auto ok = AppendCommaIds(flag, val, meta.mod_install_ids); !ok) return std::unexpected(ok.error());
    } else if (flag == "--mod-update") {
        if (auto ok = AppendCommaIds(flag, val, meta.mod_update_ids); !ok) return std::unexpected(ok.error());
    } else if (flag == "--mod-uninstall") {
        if (auto ok = AppendCommaIds(flag, val, meta.mod_uninstall_ids); !ok) return std::unexpected(ok.error());
    } else if (flag == "--mod-enable") {
        if (auto ok = AppendCommaIds(flag, val, meta.mod_enable_ids); !ok) return std::unexpected(ok.error());
    } else if (flag == "--mod-disable") {
        if (auto ok = AppendCommaIds(flag, val, meta.mod_disable_ids); !ok) return std::unexpected(ok.error());
    } else {
        return false;
    }
    return true;
}

[[nodiscard]] Expected<void, Str> ApplyValueFlag(StrView flag, StrView val, LauncherConfig& cfg,
                                                 LauncherCliMeta& meta) {
    const auto int_res = TryApplyIntFlag(flag, val, cfg);
    if (!int_res) return std::unexpected(int_res.error());
    if (*int_res) return {};
    const auto mod_res = TryApplyModValueFlag(flag, val, cfg, meta);
    if (!mod_res) return std::unexpected(mod_res.error());
    if (*mod_res) return {};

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
    } else if (flag == "--mod-store-list") {
        meta.mod_store_list = true;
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

[[nodiscard]] Str FormatHumanSize(u64 bytes) {
    if (bytes < kBytesPerKiB) return std::format("{} B", bytes);
    if (bytes < kBytesPerMiB) {
        return std::format("{:.1f} KiB", static_cast<f64>(bytes) / static_cast<f64>(kBytesPerKiB));
    }
    if (bytes < kBytesPerGiB) {
        return std::format("{:.1f} MiB", static_cast<f64>(bytes) / static_cast<f64>(kBytesPerMiB));
    }
    return std::format("{:.2f} GiB", static_cast<f64>(bytes) / static_cast<f64>(kBytesPerGiB));
}

[[nodiscard]] StrView StatusBadge(client::updater::ModStoreItemStatus status) noexcept {
    switch (status) {
    case client::updater::ModStoreItemStatus::Installed:
        return "[Installed]";
    case client::updater::ModStoreItemStatus::UpdateAvailable:
        return "[Update]";
    case client::updater::ModStoreItemStatus::Available:
        return "[Available]";
    case client::updater::ModStoreItemStatus::Incompatible:
        return "[Incompatible]";
    }
    return "[Available]";
}

[[nodiscard]] client::updater::UpdateFetchFn MakeLauncherFetchFn(const Str& mods_dir) {
    auto fallback = client::updater::MakeDefaultModStoreFetch();
    return [fallback = std::move(fallback), mods_dir](StrView url,
                                                      usize max_bytes) -> client::updater::UpdateFetchResponse {
        if (!url.starts_with("https://")) {
            return fallback(url, max_bytes);
        }
        client::updater::UpdateFetchResponse resp{};
        resp.final_url = Str{url};
        if (auto ok = client::updater::ValidateModStoreUrl(url, true); !ok) {
            resp.error = std::move(ok.error());
            return resp;
        }
        std::error_code ec;
        const fs::path stage_dir = PathFromUtf8(mods_dir.empty() ? StrView{"."} : StrView{mods_dir}) / ".fetch-stage";
        fs::create_directories(stage_dir, ec);
        if (ec) {
            resp.error = std::format("failed to prepare download staging directory: {}", ec.message());
            return resp;
        }
        const fs::path stage_file = stage_dir / "payload.tmp";
        fs::remove(stage_file, ec);

        const std::vector<Str> curl_args{
            "curl",          "--fail", "--silent", "--show-error",         "--location", "--proto", "=https",
            "--proto-redir", "=https", "--output", PathToUtf8(stage_file), "--",         Str{url},
        };
        const auto rc = platform::os::SpawnAndWait(curl_args);
        if (!rc || *rc != 0) {
            fs::remove(stage_file, ec);
            resp.error = !rc ? rc.error() : std::format("curl download failed with exit code {}", *rc);
            return resp;
        }
        std::ifstream in(stage_file, std::ios::binary);
        if (!in.is_open()) {
            fs::remove(stage_file, ec);
            resp.error = "failed to read staged HTTPS download";
            return resp;
        }
        Str body((std::istreambuf_iterator<c8>(in)), std::istreambuf_iterator<c8>());
        in.close();
        fs::remove(stage_file, ec);
        fs::remove(stage_dir, ec);
        if (max_bytes > 0u && body.size() > max_bytes) {
            resp.truncated = true;
            resp.error = "HTTPS response exceeded max_bytes limit";
            return resp;
        }
        resp.ok = true;
        resp.status_code = client::updater::kHttpStatusOk;
        resp.body = std::move(body);
        return resp;
    };
}

void AppendInstalledEnabledMods(const LauncherConfig& cfg, std::vector<Str>& effective_mods) {
    if (cfg.vanilla || cfg.mods_dir.empty()) return;
    client::updater::ModStoreService store{client::updater::ModStoreConfig{.mods_dir = cfg.mods_dir}};
    if (!store.ScanInstalled().has_value()) return;
    for (const auto& rec : store.InstalledMods()) {
        if (!rec.enabled || rec.archive_path.empty()) continue;
        if (std::ranges::find(effective_mods, rec.archive_path) == effective_mods.end()) {
            effective_mods.push_back(rec.archive_path);
        }
    }
}

[[nodiscard]] Expected<bool, Str> TryConsumeOptionalModUpdateFlag(StrView arg, int& i, int argc, char** argv,
                                                                  LauncherCliMeta& meta) {
    if (arg != "--mod-update") return false;
    if (i + 1 < argc && argv[i + 1][0] != '-') {
        if (auto ok = AppendCommaIds(arg, argv[++i], meta.mod_update_ids); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    } else {
        meta.mod_update_all = true;
    }
    return true;
}

[[nodiscard]] bool RunModStoreInstallAndUpdate(client::updater::ModStoreService& store, const LauncherCliMeta& meta,
                                               LauncherModCommandResult& result) {
    if (!meta.mod_install_ids.empty()) {
        const auto outcome = store.InstallBatch(meta.mod_install_ids);
        if (!outcome.ok) {
            result.stderr_text = outcome.error + "\n";
            return false;
        }
        for (const auto& inst : outcome.installed) {
            result.stdout_text += std::format("Installed {} -> {}\n", inst.id, inst.installed_path);
        }
        for (const Str& skipped : outcome.skipped) {
            result.stdout_text += std::format("Already up to date: {}\n", skipped);
        }
    }
    if (meta.mod_update_all || !meta.mod_update_ids.empty()) {
        const auto outcome = meta.mod_update_ids.empty() ? store.UpdateAll() : store.UpdateMods(meta.mod_update_ids);
        if (!outcome.ok) {
            result.stderr_text = outcome.error + "\n";
            return false;
        }
        if (outcome.installed.empty()) {
            result.stdout_text += "All installed mods are up to date.\n";
        } else {
            for (const auto& inst : outcome.installed) {
                result.stdout_text += std::format("Updated {} -> {}\n", inst.id, inst.installed_path);
            }
        }
    }
    return true;
}

[[nodiscard]] bool RunModStoreStateMutations(client::updater::ModStoreService& store, const LauncherCliMeta& meta,
                                             LauncherModCommandResult& result) {
    for (const Str& id : meta.mod_enable_ids) {
        if (auto res = store.SetEnabled(id, true); !res) {
            result.stderr_text = res.error() + "\n";
            return false;
        }
        result.stdout_text += std::format("Enabled {}\n", id);
    }
    for (const Str& id : meta.mod_disable_ids) {
        if (auto res = store.SetEnabled(id, false); !res) {
            result.stderr_text = res.error() + "\n";
            return false;
        }
        result.stdout_text += std::format("Disabled {}\n", id);
    }
    for (const Str& id : meta.mod_uninstall_ids) {
        if (auto res = store.Uninstall(id); !res) {
            result.stderr_text = res.error() + "\n";
            return false;
        }
        result.stdout_text += std::format("Uninstalled {}\n", id);
    }
    return true;
}

void AppendModStoreListOutput(const client::updater::ModStoreService& store, StrView category, Str& out) {
    const auto items = store.Query(client::updater::ModStoreQuery{.category = Str{category}});
    if (items.empty()) {
        out += "No matching mods found.\n";
        return;
    }
    for (const auto& item : items) {
        const Str ver = item.entry.version.empty() ? Str{"-"} : ("v" + item.entry.version);
        const Str cat = item.entry.category.empty() ? Str{"general"} : item.entry.category;
        const Str state_tag = item.installed ? (item.enabled ? " [Enabled]" : " [Disabled]") : Str{};
        out += std::format("{} {} ({}) [{}] {} ({}){}\n", StatusBadge(item.status), item.entry.id, item.entry.name, cat,
                           ver, FormatHumanSize(item.entry.size_bytes), state_tag);
    }
}

[[nodiscard]] Expected<std::pair<StrView, StrView>, Str> SplitCliFlagAndValue(StrView arg, int& i, int argc,
                                                                              char** argv) {
    if (const usize eq = arg.find('='); eq != StrView::npos) {
        return std::pair{arg.substr(0u, eq), arg.substr(eq + 1u)};
    }
    if (i + 1 < argc) {
        return std::pair{arg, StrView{argv[++i]}};
    }
    return std::unexpected(Str{"missing value for flag: "} + Str{arg});
}

void ReadOptionalStr(const toml::Table& t, StrView key, Str& dst) {
    if (auto s = t.GetString(key)) dst = Str{*s};
}

void ReadOptionalBool(const toml::Table& t, StrView key, bool& dst) {
    if (auto b = t.GetBool(key)) dst = *b;
}

void LoadConfigCoreFields(const toml::Table& t, LauncherConfig& cfg) {
    ReadOptionalStr(t, "disc", cfg.disc);
    ReadOptionalStr(t, "save_dir", cfg.save_dir);
    ReadOptionalStr(t, "renderer", cfg.renderer);
    ReadOptionalStr(t, "preset", cfg.preset);
    ReadOptionalStr(t, "difficulty", cfg.difficulty);
    ReadOptionalStr(t, "vsync", cfg.vsync);
    ReadOptionalStr(t, "ui_backend", cfg.ui_backend);
    if (auto n = t.GetI64("fps"); n && *n > 0) cfg.fps = static_cast<u32>(*n);
    if (auto n = t.GetI64("scale"); n && *n >= 0) cfg.scale = static_cast<u32>(*n);
    ReadOptionalBool(t, "widescreen", cfg.widescreen);
    ReadOptionalBool(t, "fullscreen", cfg.fullscreen);
    ReadOptionalBool(t, "windowed", cfg.windowed);
    ReadOptionalBool(t, "mute", cfg.mute);
}

void LoadConfigUpdatesSection(const toml::Table& t, LauncherConfig& cfg) {
    const toml::Table* updates = t.GetTable("updates");
    if (updates == nullptr) return;
    if (auto s = updates->GetString("channel"); s && !s->empty()) {
        cfg.update_channel = Str{*s};
    } else if (auto alt = updates->GetString("update_channel"); alt && !alt->empty()) {
        cfg.update_channel = Str{*alt};
    }
    ReadOptionalStr(*updates, "skip_version", cfg.skip_version);
    if (auto b = updates->GetBool("check_automatically")) {
        cfg.check_updates_automatically = *b;
    } else if (auto alt = updates->GetBool("check_updates_automatically")) {
        cfg.check_updates_automatically = *alt;
    }
    ReadOptionalBool(*updates, "offline_mode", cfg.offline_mode);
}

void LoadConfigModStoreSection(const toml::Table& t, LauncherConfig& cfg) {
    const toml::Table* store_tbl = t.GetTable("mod_store");
    if (store_tbl == nullptr) return;
    ReadOptionalStr(*store_tbl, "mods_dir", cfg.mods_dir);
    ReadStringArray(*store_tbl, "catalogs", cfg.mod_catalogs);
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
    LoadConfigCoreFields(t, cfg);
    LoadConfigGameplayFields(t, cfg);
    LoadConfigUpdatesSection(t, cfg);
    LoadConfigModStoreSection(t, cfg);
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
    if (!cfg.mods_dir.empty() || !cfg.mod_catalogs.empty()) {
        toml::Table& store_tbl = t.EnsureTable("mod_store");
        store_tbl.Set("mods_dir", toml::Value{cfg.mods_dir});
        WriteStringArray(store_tbl, "catalogs", cfg.mod_catalogs);
    }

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

    std::vector<Str> effective_mods = cfg.mods;
    AppendInstalledEnabledMods(cfg, effective_mods);
    for (const auto& m : effective_mods) push_kv("--mod", m);
    for (const auto& pr : cfg.providers) push_kv("--provider", pr);
    return args;
}

core::Expected<void, core::Str> ParseLauncherCli(int argc, char** argv, LauncherConfig& cfg, LauncherCliMeta& meta) {
    for (int i = 1; i < argc; ++i) {
        const StrView arg = argv[i];
        if (ApplyBoolFlag(arg, cfg, meta)) continue;
        const auto opt_upd = TryConsumeOptionalModUpdateFlag(arg, i, argc, argv, meta);
        if (!opt_upd) return std::unexpected(opt_upd.error());
        if (*opt_upd) continue;
        if (!arg.empty() && arg.front() != '-') {
            cfg.disc = Str{arg};
            continue;
        }
        const auto kv = SplitCliFlagAndValue(arg, i, argc, argv);
        if (!kv) return std::unexpected(kv.error());
        if (auto res = ApplyValueFlag(kv->first, kv->second, cfg, meta); !res) return res;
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

core::Str ResolveLauncherModsDir(const LauncherConfig& cfg, core::StrView app_name) {
    if (!cfg.mods_dir.empty()) return cfg.mods_dir;
    if (!cfg.save_dir.empty()) return PathToUtf8(PathFromUtf8(cfg.save_dir) / "mods");
    const Str user_dir = platform::DefaultUserDataDir(app_name.empty() ? StrView{"engine"} : app_name);
    if (!user_dir.empty()) return PathToUtf8(PathFromUtf8(user_dir) / "mods");
    return "mods";
}

std::vector<core::Str> ResolveLauncherCatalogUrls(const LauncherConfig& cfg, core::StrView argv0) {
    if (!cfg.mod_catalogs.empty()) return cfg.mod_catalogs;
    if (const char* env_cat = std::getenv("ENGINE_MOD_CATALOG"); env_cat != nullptr && *env_cat != '\0') {
        return {Str{env_cat}};
    }
    std::error_code ec;
    std::vector<fs::path> probe_paths{};
    if (!argv0.empty()) {
        const fs::path self_dir = PathFromUtf8(argv0).parent_path();
        if (!self_dir.empty()) {
            probe_paths.push_back(self_dir / "packs" / "catalog.toml");
            probe_paths.push_back(self_dir.parent_path() / "packs" / "catalog.toml");
        }
    }
    probe_paths.push_back(fs::path{"packs"} / "catalog.toml");
    for (const fs::path& candidate : probe_paths) {
        if (fs::is_regular_file(candidate, ec) && !ec) {
            return {PathToUtf8(candidate)};
        }
    }
    return {};
}

LauncherModCommandResult RunLauncherModStoreCommand(const LauncherConfig& cfg, const LauncherCliMeta& meta,
                                                    core::StrView argv0, core::StrView app_name,
                                                    client::updater::UpdateFetchFn fetch_override) {
    LauncherModCommandResult result{};
    const Str mods_dir = ResolveLauncherModsDir(cfg, app_name);
    const std::vector<Str> catalog_urls = ResolveLauncherCatalogUrls(cfg, argv0);

    client::updater::ModStoreConfig store_cfg{};
    store_cfg.mods_dir = mods_dir;
    store_cfg.allow_custom_sources = true;
    store_cfg.fetch_fn = fetch_override ? std::move(fetch_override) : MakeLauncherFetchFn(mods_dir);
    for (const Str& url : catalog_urls) {
        store_cfg.catalogs.push_back(client::updater::ModCatalogSource{
            .url = url,
            .label = url,
            .allow_custom_source = true,
        });
    }

    client::updater::ModStoreService store{std::move(store_cfg)};
    if (auto scanned = store.ScanInstalled(); !scanned) {
        result.stderr_text = scanned.error() + "\n";
        return result;
    }

    const bool needs_catalog =
        meta.mod_store_list || !meta.mod_install_ids.empty() || meta.mod_update_all || !meta.mod_update_ids.empty();
    if (needs_catalog) {
        const auto refreshed = store.RefreshCatalogs();
        if (!refreshed.ok) {
            for (const Str& err : refreshed.errors) {
                result.stderr_text += err + "\n";
            }
            if (result.stderr_text.empty()) result.stderr_text = "failed to load mod store catalogs\n";
            return result;
        }
    }

    if (!RunModStoreInstallAndUpdate(store, meta, result)) return result;
    if (!RunModStoreStateMutations(store, meta, result)) return result;
    if (meta.mod_store_list) {
        AppendModStoreListOutput(store, meta.mod_category, result.stdout_text);
    }

    result.ok = true;
    return result;
}

} // namespace launcher
