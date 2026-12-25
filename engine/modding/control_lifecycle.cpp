#include "control_stage_internal.hpp"
#include "storage_codec.hpp"

#include <algorithm>
#include <simdjson.h>
#include <utility>

namespace modding {

namespace {

[[nodiscard]] std::vector<byte> EncodeStringList(Span<const Str> items) {
    Str joined;
    for (usize i = 0; i < items.size(); ++i) {
        if (i > 0) joined.push_back('\n');
        joined += items[i];
    }
    const auto bytes = std::as_bytes(std::span{joined});
    return {bytes.begin(), bytes.end()};
}

[[nodiscard]] std::vector<Str> DecodeStringList(ByteSpan bytes) {
    std::vector<Str> out;
    StrView sv{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    while (!sv.empty()) {
        const usize nl = sv.find('\n');
        if (nl == StrView::npos) {
            out.emplace_back(sv);
            break;
        }
        if (nl > 0) out.emplace_back(sv.substr(0, nl));
        sv.remove_prefix(nl + 1u);
    }
    return out;
}

[[nodiscard]] Expected<void, Str> RestoreModStorageFromSave(ControlStage::Impl& impl,
                                                            const sim::SaveEnvelope& envelope) {
    lua_State* l = impl.vm.l;
    for (const Str& mod_id : impl.mod_order) {
        auto& st = impl.mods.at(mod_id);
        if (const auto* rec = envelope.FindRecord("mod.storage." + mod_id)) {
            if (auto ok = detail::DecodeLuaTable(l, rec->payload); !ok) return std::unexpected(std::move(ok.error()));
            if (st.storage_ref != LUA_NOREF) lua_unref(l, st.storage_ref);
            st.storage_ref = lua_ref(l, -1);
            lua_pop(l, 1);
            lua_getref(l, st.env_ref);
            lua_getref(l, st.storage_ref);
            lua_setfield(l, -2, "storage");
            lua_pop(l, 1);
        }
        if (const auto* mrec = envelope.FindRecord("mod.migrations." + mod_id)) {
            st.applied_migrations = DecodeStringList(mrec->payload);
        }
    }
    return {};
}

[[nodiscard]] Expected<void, Str> RunOnLoadCallbacks(ControlStage::Impl& impl) {
    lua_State* l = impl.vm.l;
    impl.in_on_load = true;
    for (const Str& mod_id : impl.mod_order) {
        const auto& st = impl.mods.at(mod_id);
        if (st.on_load_ref == LUA_NOREF) continue;
        lua_getref(l, st.storage_ref);
        detail::SetTableTreeReadOnly(l, -1, true);
        lua_pop(l, 1);

        lua_getref(l, st.on_load_ref);
        const int rc = impl.vm.PcallWithQuota(mod_id, 0, 0);

        lua_getref(l, st.storage_ref);
        detail::SetTableTreeReadOnly(l, -1, false);
        lua_pop(l, 1);

        if (rc != 0) {
            impl.in_on_load = false;
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_load error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    impl.in_on_load = false;
    return {};
}

} // namespace

Expected<void, Str> ControlStage::Impl::RunJsonMigration(StrView json_text) {
    constexpr usize kMaxMigrationJsonDepth = 32u;
    simdjson::dom::parser parser(kMaxMigrationBytes);
    if (parser.allocate(json_text.size(), kMaxMigrationJsonDepth) != simdjson::SUCCESS) {
        return std::unexpected(Str{"failed to allocate JSON migration parser"});
    }
    simdjson::dom::element root;
    if (parser.parse(json_text.data(), json_text.size()).get(root) != simdjson::SUCCESS || !root.is_object()) {
        return std::unexpected(Str{"invalid JSON migration"});
    }
    simdjson::dom::object root_obj{};
    if (root.get_object().get(root_obj) != simdjson::SUCCESS) {
        return std::unexpected(Str{"invalid JSON migration"});
    }
    for (const auto field : root_obj) {
        simdjson::dom::array pairs{};
        if (field.value.get_array().get(pairs) != simdjson::SUCCESS) {
            return std::unexpected(Str{"JSON migration category must map to array of pairs"});
        }
        auto& cat_map = migration_renames[Str(field.key)];
        for (const auto pair : pairs) {
            simdjson::dom::array entry{};
            if (pair.get_array().get(entry) != simdjson::SUCCESS || entry.size() != 2u) {
                return std::unexpected(Str{"JSON migration entry must be [old_id, new_id]"});
            }
            StrView old_id;
            StrView new_id;
            if (entry.at(0).get_string().get(old_id) != simdjson::SUCCESS ||
                entry.at(1).get_string().get(new_id) != simdjson::SUCCESS) {
                return std::unexpected(Str{"JSON migration pair elements must be strings"});
            }
            cat_map.insert_or_assign(Str(old_id), Str(new_id));
        }
    }
    return {};
}

Expected<void, Str> ControlStage::Impl::RunMigrationsForMod(ControlModState& st, MigrationReport& report) {
    if (!st.mount) return {};
    auto entries = st.mount->List("migrations");
    if (!entries) return {};
    std::vector<Str> files;
    for (const auto& e : *entries) {
        if (!e.directory && (e.name.ends_with(".json") || e.name.ends_with(".luau"))) {
            files.push_back(e.name);
        }
    }
    std::ranges::sort(files);
    for (const Str& fname : files) {
        if (std::ranges::find(st.applied_migrations, fname) != st.applied_migrations.end()) continue;
        const Str full_path = "migrations/" + fname;
        auto content = io::ReadText(*st.mount, full_path, kMaxMigrationBytes);
        if (!content) return std::unexpected(Str{"failed reading migration '"} + full_path + "'");
        if (fname.ends_with(".json")) {
            if (auto ok = RunJsonMigration(*content); !ok) return ok;
            report.applied_json.push_back(st.manifest.id + "/" + fname);
        } else {
            const Str chunk = st.manifest.id + "/" + full_path;
            if (auto ok = vm.RunChunk(st.manifest.id, chunk, *content); !ok) return ok;
            report.applied_luau.push_back(st.manifest.id + "/" + fname);
        }
        st.applied_migrations.push_back(fname);
    }
    return {};
}

Expected<void, Str> ControlStage::Impl::RunConfigurationChanged(const sim::SaveModDiffReport& diff) {
    constexpr int kConfigPayloadFieldCount = 4;
    lua_State* l = vm.l;
    for (const Str& mod_id : mod_order) {
        const auto it = mods.find(mod_id);
        if (it == mods.end() || it->second.on_config_changed_ref == LUA_NOREF) continue;
        lua_getref(l, it->second.on_config_changed_ref);
        lua_createtable(l, 0, kConfigPayloadFieldCount);

        lua_createtable(l, 0, static_cast<int>(diff.added.size() + diff.missing.size() + diff.changed.size()));
        auto push_change = [&](const sim::SaveModDiffEntry& e) {
            lua_createtable(l, 0, 2);
            if (e.saved) {
                lua_pushlstring(l, e.saved->version.data(), e.saved->version.size());
                lua_setfield(l, -2, "old_version");
            }
            if (e.active) {
                lua_pushlstring(l, e.active->version.data(), e.active->version.size());
                lua_setfield(l, -2, "new_version");
            }
            lua_setfield(l, -2, e.pack_id.c_str());
        };
        for (const auto& e : diff.added) push_change(e);
        for (const auto& e : diff.missing) push_change(e);
        for (const auto& e : diff.changed) push_change(e);
        lua_setfield(l, -2, "mod_changes");

        auto push_id_list = [&](const char* field, const std::vector<sim::SaveModDiffEntry>& list) {
            lua_createtable(l, static_cast<int>(list.size()), 0);
            for (usize i = 0; i < list.size(); ++i) {
                lua_pushlstring(l, list[i].pack_id.data(), list[i].pack_id.size());
                lua_rawseti(l, -2, static_cast<int>(i + 1u));
            }
            lua_setfield(l, -2, field);
        };
        push_id_list("added", diff.added);
        push_id_list("missing", diff.missing);
        push_id_list("changed", diff.changed);

        if (vm.PcallWithQuota(mod_id, 1, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_configuration_changed failed");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    return {};
}

ControlStage::Impl::ReloadBackup ControlStage::Impl::StashForReload(const Str& key, ControlModState& st) {
    ReloadBackup backup{
        st.env_ref, st.on_init_ref, st.on_load_ref, st.on_config_changed_ref, std::move(st.rules), {}, {}, {}};
    for (const auto& r : backup.rules) {
        if (auto* pipe = world.Rules().find<sim::LuauRuleContext>(r.pipe_id)) {
            (void)pipe->DetachRule(r.owner, r.rule_id);
        }
    }
    std::erase_if(nth_tick_handlers, [&](NthTickHandler& h) {
        if (h.mod_id != key) return false;
        backup.ticks.push_back(std::move(h));
        return true;
    });
    std::erase_if(event_handlers, [&](FilteredEventHandler& h) {
        if (h.mod_id != key) return false;
        backup.events.push_back(std::move(h));
        return true;
    });
    for (auto rit = remote_interfaces.begin(); rit != remote_interfaces.end();) {
        if (rit->second.owner_mod == key) {
            backup.remotes.insert_or_assign(rit->first, std::move(rit->second));
            rit = remote_interfaces.erase(rit);
        } else {
            ++rit;
        }
    }
    st.on_init_ref = LUA_NOREF;
    st.on_load_ref = LUA_NOREF;
    st.on_config_changed_ref = LUA_NOREF;
    st.rules.clear();
    return backup;
}

void ControlStage::Impl::RestoreReloadBackup(const Str& key, ControlModState& st, ReloadBackup& backup) {
    UnrefHandlersForMod(key, st);
    if (st.env_ref != LUA_NOREF) lua_unref(vm.l, st.env_ref);
    st.env_ref = backup.env_ref;
    vm.mod_envs.insert_or_assign(key, backup.env_ref);
    st.on_init_ref = backup.init_ref;
    st.on_load_ref = backup.load_ref;
    st.on_config_changed_ref = backup.cfg_ref;
    st.rules = std::move(backup.rules);
    for (const auto& r : st.rules) {
        world.Rules().GetOrCreate<sim::LuauRuleContext>(r.pipe_id).AddRule(r.owner, r.rule_id, r.stage, r.priority,
                                                                           r.fn);
    }
    for (auto& h : backup.ticks) nth_tick_handlers.push_back(std::move(h));
    for (auto& e : backup.events) event_handlers.push_back(std::move(e));
    for (auto& [k, v] : backup.remotes) remote_interfaces.insert_or_assign(k, std::move(v));
}

void ControlStage::Impl::ReleaseReloadBackup(const ReloadBackup& backup) const {
    lua_State* l = vm.l;
    if (backup.env_ref != LUA_NOREF) lua_unref(l, backup.env_ref);
    if (backup.init_ref != LUA_NOREF) lua_unref(l, backup.init_ref);
    if (backup.load_ref != LUA_NOREF) lua_unref(l, backup.load_ref);
    if (backup.cfg_ref != LUA_NOREF) lua_unref(l, backup.cfg_ref);
    for (const auto& r : backup.rules) lua_unref(l, r.fn_ref);
    for (const auto& h : backup.ticks) lua_unref(l, h.fn_ref);
    for (const auto& e : backup.events) lua_unref(l, e.fn_ref);
    for (const auto& [_, entry] : backup.remotes) {
        for (const auto& [fn_key, ref] : entry.functions) {
            (void)fn_key;
            lua_unref(l, ref);
        }
    }
}

Expected<usize, Str> ControlStage::LoadControl(Span<const MountedPackInfo> ordered_packs,
                                               const FrozenSettings& settings, const PrototypeStore& store) {
    if (m_impl->vm.l == nullptr) return std::unexpected(Str{"Luau control VM not initialized"});
    m_impl->store = &store;

    detail::PushFrozenSettingsTable(m_impl->vm.l, settings, false);
    lua_setglobal(m_impl->vm.l, "settings");
    luaL_sandbox(m_impl->vm.l);

    usize executed = 0;
    for (const auto& pack : ordered_packs) {
        if (pack.mount) m_impl->vm.mod_mounts.insert_or_assign(pack.manifest.id, pack.mount);
        auto& st = m_impl->mods[pack.manifest.id];
        st.manifest = pack.manifest;
        st.mount = pack.mount;
        m_impl->mod_order.push_back(pack.manifest.id);
        m_impl->SetupModEnvironment(st, true);

        if (!pack.mount) continue;
        auto src = PackPlanner::FindPackScript(*pack.mount, "control", m_impl->vm.quotas.max_script_bytes);
        if (!src) continue;
        const Str chunk = pack.manifest.id + "/control.luau";
        if (auto r = m_impl->vm.RunChunk(pack.manifest.id, chunk, *src); !r) {
            return std::unexpected(Str{"Stage 2 control error in '"} + pack.manifest.id + "': " + r.error());
        }
        ++executed;
    }
    return executed;
}

Expected<void, Str> ControlStage::InitNewGame() {
    lua_State* l = m_impl->vm.l;
    for (const Str& mod_id : m_impl->mod_order) {
        const auto it = m_impl->mods.find(mod_id);
        if (it == m_impl->mods.end() || it->second.on_init_ref == LUA_NOREF) continue;
        lua_getref(l, it->second.on_init_ref);
        if (m_impl->vm.PcallWithQuota(mod_id, 0, 0) != 0) {
            const char* err = lua_tostring(l, -1);
            Str msg = err != nullptr ? Str(err) : Str("on_init error");
            lua_pop(l, 1);
            return std::unexpected(std::move(msg));
        }
    }
    return {};
}

Expected<MigrationReport, Str> ControlStage::LoadFromSave(const sim::SaveEnvelope& envelope) {
    MigrationReport report{};
    if (auto ok = RestoreModStorageFromSave(*m_impl, envelope); !ok) return std::unexpected(std::move(ok.error()));
    if (auto ok = RunOnLoadCallbacks(*m_impl); !ok) return std::unexpected(std::move(ok.error()));

    for (const Str& mod_id : m_impl->mod_order) {
        if (auto ok = m_impl->RunMigrationsForMod(m_impl->mods.at(mod_id), report); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
    }

    std::vector<sim::SaveModRef> active_mods;
    active_mods.reserve(m_impl->mod_order.size());
    for (const Str& mod_id : m_impl->mod_order) {
        const auto& m = m_impl->mods.at(mod_id).manifest;
        active_mods.push_back(sim::SaveModRef{m.id, FormatSemVer(m.version), m.content_digest});
    }
    const sim::SaveModDiffReport diff = envelope.Diff(active_mods);
    if (!diff.empty()) {
        if (auto ok = m_impl->RunConfigurationChanged(diff); !ok) return std::unexpected(std::move(ok.error()));
    }
    return report;
}

Expected<void, Str> ControlStage::SaveToEnvelope(sim::SaveEnvelope& envelope) const {
    lua_State* l = m_impl->vm.l;
    envelope.mods.clear();
    for (const Str& mod_id : m_impl->mod_order) {
        const auto& st = m_impl->mods.at(mod_id);
        envelope.mods.push_back(
            sim::SaveModRef{st.manifest.id, FormatSemVer(st.manifest.version), st.manifest.content_digest});
        lua_getref(l, st.storage_ref);
        auto encoded = detail::EncodeLuaTable(l, -1);
        lua_pop(l, 1);
        if (!encoded) return std::unexpected(std::move(encoded.error()));
        auto up =
            envelope.UpsertRecord(sim::SaveRecord{"mod.storage." + mod_id, kSaveTagModStorage, std::move(*encoded)});
        if (!up) return std::unexpected(Str{"failed to write mod storage record to OBS2"});

        if (!st.applied_migrations.empty()) {
            auto mup = envelope.UpsertRecord(sim::SaveRecord{"mod.migrations." + mod_id, kSaveTagModMigrations,
                                                             EncodeStringList(st.applied_migrations)});
            if (!mup) return std::unexpected(Str{"failed to write mod migrations record to OBS2"});
        }
    }
    return {};
}

Expected<void, Str> ControlStage::ReloadMod(StrView mod_id, StrView new_control_source) {
    const Str key(mod_id);
    const auto it = m_impl->mods.find(key);
    if (it == m_impl->mods.end()) return std::unexpected(Str{"unknown mod '"} + key + "'");
    if (auto syntax = sim::LuauHost::ValidateLuauSyntax(new_control_source); !syntax) {
        return std::unexpected(Str{"syntax error: "} + syntax.error().message);
    }

    auto& st = it->second;
    auto backup = m_impl->StashForReload(key, st);
    m_impl->vm.mod_envs.erase(key);
    m_impl->vm.ResetModRequireCache(key);
    m_impl->SetupModEnvironment(st, false);

    if (auto res = m_impl->vm.RunChunk(key, key + "/control.luau", new_control_source); !res) {
        m_impl->RestoreReloadBackup(key, st, backup);
        return std::unexpected(Str{"control reload failed: "} + res.error());
    }
    m_impl->ReleaseReloadBackup(backup);
    ++st.reload_generation;
    return {};
}

} // namespace modding
