#include <bof3/assets/schema/cooked_content.hpp>
#include <bof3/assets/schema/ui_art.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3::scene {
namespace {

constexpr usize kMaxCookedChunkBytes = 64u * 1024u * 1024u;
constexpr usize kMaxCookedAreaBytes = 32u * 1024u * 1024u;

struct VfsCookedAreaSource {
    const sdk::HostServiceTable* services = nullptr;
};

[[nodiscard]] bool ReadVfsBytes(const sdk::HostServiceTable* services, StrView path, usize max_bytes,
                                std::vector<byte>& out) {
    out.clear();
    if (!sdk::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return false;
    }
    const Str path_str{path};
    sdk::FileStat info{};
    if (!services->vfs->stat_file(services->host, path_str.c_str(), &info)) return false;
    if (!info.exists || info.is_directory || info.size == 0u || info.size > max_bytes) return false;
    out.resize(static_cast<usize>(info.size));
    usize read_size = 0u;
    if (!services->vfs->read_file(services->host, path_str.c_str(), reinterpret_cast<u8*>(out.data()), out.size(),
                                  &read_size)) {
        out.clear();
        return false;
    }
    out.resize(read_size);
    return !out.empty();
}

bool LoadCookedAreaFromVfsThunk(void* ctx, u32 index, FieldMap* out, Str* error) {
    auto* src = static_cast<VfsCookedAreaSource*>(ctx);
    if (src == nullptr || out == nullptr) {
        if (error != nullptr) *error = "cooked area loader missing context";
        return false;
    }
    std::vector<byte> bytes;
    const Str path = CookedAreaPath(index);
    if (!ReadVfsBytes(src->services, path, kMaxCookedAreaBytes, bytes)) {
        if (error != nullptr) *error = "missing cooked area: " + path;
        return false;
    }
    auto decoded = DecodeFieldMap(bytes);
    if (!decoded) {
        if (error != nullptr) *error = decoded.error();
        return false;
    }
    *out = std::move(*decoded);
    return true;
}

[[nodiscard]] bool LoadCookedImages(const sdk::HostServiceTable* services, StrView path,
                                    std::vector<sim::RenderImage>& target, std::vector<byte>& buf) {
    if (!ReadVfsBytes(services, path, kMaxCookedChunkBytes, buf)) return true;
    auto decoded = DecodeRenderImageTable(buf);
    if (!decoded) return false;
    target = std::move(*decoded);
    return true;
}

[[nodiscard]] bool LoadCookedEnemyAnims(const sdk::HostServiceTable* services, u32 shard_count,
                                        std::vector<BattleAnimation>& target, std::vector<byte>& buf) {
    for (u32 i = 0u; i < shard_count; ++i) {
        if (!ReadVfsBytes(services, CookedEnemyAnimShardPath(i), kMaxCookedChunkBytes, buf)) return false;
        if (!DecodeBattleAnimationShard(buf, target)) return false;
    }
    return true;
}

void ShellSpuSynthCallback(void* user_data, f32* out_interleaved, u32 frame_count, u32 channels, u32 sample_rate) {
    auto* synth = static_cast<audio::SPUSynth*>(user_data);
    if (synth == nullptr || out_interleaved == nullptr || frame_count == 0u) return;
    const AudioSynthNode node = synth->AsSynthNode();
    if (node.render_fn != nullptr) {
        node.render_fn(node.userdata, out_interleaved, frame_count, channels, sample_rate);
    }
}

void ExecuteAreaSetupLists(FieldScene& field, const FieldMap& area, u32 scene_number, u32 scene_step,
                           const bof3::core::FlagBank& flags, story::ScenarioState& scenario_state) {
    field.setup_records_executed = 0u;
    if (area.setup_lists.empty()) return;
    constexpr u32 kByteMask = 0xFFu;
    script::SetupStreamState setup_state{};
    setup_state.scenario_id = static_cast<u8>(scene_number & kByteMask);
    setup_state.scenario_state = static_cast<u8>(scene_step & kByteMask);
    setup_state.area_id = field.area_id;
    setup_state.script_vars = scenario_state.script_vars;
    for (u32 bit = 0u; bit < script::kSetupFlagTableSize; ++bit) {
        setup_state.event_flags[bit] = flags.Test(bit);
    }
    for (const auto& list : area.setup_lists) {
        if (list.empty()) continue;
        const auto res = field.setup_vm.Execute(list, setup_state);
        field.setup_records_executed += res.records_executed;
    }
    scenario_state.script_vars = setup_state.script_vars;
}

} // namespace

bool SceneHost::AttachCookedContentFromVfs(const sdk::HostServiceTable* services) {
    std::vector<byte> buf;
    if (!ReadVfsBytes(services, kCookedHeaderPath, kMaxCookedChunkBytes, buf)) return false;
    const auto hdr = DecodeCookedHeader(buf);
    if (!hdr) return false;

    auto cooked = std::make_shared<GameContent>();
    if (!ReadVfsBytes(services, kCookedCatalogPath, kMaxCookedChunkBytes, buf) || !DecodeCookedCatalog(buf, *cooked)) {
        return false;
    }
    if (!LoadCookedImages(services, kCookedSpritesPath, cooked->sprites, buf) ||
        !LoadCookedImages(services, kCookedArtPath, cooked->art, buf) ||
        !LoadCookedImages(services, kCookedEnemiesPath, cooked->enemies, buf)) {
        return false;
    }
    if (ReadVfsBytes(services, kCookedPartyAnimPath, kMaxCookedChunkBytes, buf) &&
        !DecodeBattleAnimationShard(buf, cooked->party_animations)) {
        return false;
    }
    if (!LoadCookedEnemyAnims(services, hdr->enemy_anim_shard_count, cooked->enemy_animations, buf)) {
        return false;
    }

    auto source = std::make_shared<VfsCookedAreaSource>(VfsCookedAreaSource{services});
    cooked->area_source_ctx = source.get();
    cooked->load_area_fn = &LoadCookedAreaFromVfsThunk;
    cooked->area_source = std::move(source);
    m_cooked_content = std::move(cooked);
    m_content = m_cooked_content.get();
    return true;
}

void SceneHost::RefreshCookedVfsServices(const sdk::HostServiceTable* services) noexcept {
    if (!m_cooked_content || m_cooked_content->load_area_fn != &LoadCookedAreaFromVfsThunk ||
        m_cooked_content->area_source_ctx == nullptr) {
        return;
    }
    static_cast<VfsCookedAreaSource*>(m_cooked_content->area_source_ctx)->services = services;
}

void SceneHost::AttachContentFromServices(const sdk::HostServiceTable* services) {
    m_content = nullptr;
    if (sdk::SupportsVFS(services)) {
        if (services->vfs->get_content != nullptr) {
            u64 schema = 0u;
            const void* raw = nullptr;
            if (services->vfs->get_content(services->host, &schema, &raw) && schema == GameContent::kSchema &&
                raw != nullptr) {
                m_content = static_cast<const GameContent*>(raw);
            }
        }
        if (m_content == nullptr) {
            if (m_cooked_content != nullptr) {
                RefreshCookedVfsServices(services);
                m_content = m_cooked_content.get();
            } else {
                (void)AttachCookedContentFromVfs(services);
            }
        }
        std::vector<byte> scaling_buf;
        constexpr usize kMaxScalingTomlBytes = 256u * 1024u;
        if (ReadVfsBytes(services, "data/scaling.toml", kMaxScalingTomlBytes, scaling_buf)) {
            if (auto loaded = extras::LoadScalingConfigFromText(
                    StrView{reinterpret_cast<const char*>(scaling_buf.data()), scaling_buf.size()}, false)) {
                m_scaling_state = *loaded;
            }
        }
    }

    if (m_content != nullptr) {
        const usize latin_idx = std::to_underlying(UIArt::Latin);
        if (latin_idx < m_content->art.size()) {
            m_render_subhost->font_metrics = ui::BuildFontMetrics(m_content->art[latin_idx]);
        }
    }
    HydrateCatalogSubsystems();
}

void SceneHost::BuildRetailBaselineCatalog(sim::PrototypeDb& out_db, bof3::core::StableIdRegistry& out_ids) const {
    out_db.clear();
    out_ids.Clear();
    bof3::core::SeedRetailPrototypes(m_content, out_db, &out_ids);

    story::ProgramRegistry<story::boss::BossEncounter> baseline_bosses{};
    story::boss::RegisterAllBosses(baseline_bosses);
    story::boss::SeedBossPrototypes(baseline_bosses, out_db, &out_ids);

    story::ProgramRegistry<story::spells::SpellProgram> baseline_spells{};
    story::spells::RegisterAllSpells(baseline_spells);
    story::spells::SeedSpellPrototypes(baseline_spells, out_db, &out_ids);
}

void SceneHost::CommitLiveCatalog(sim::PrototypeDb catalog, bof3::core::StableIdRegistry ids) {
    if (!catalog.Frozen()) catalog.Freeze();
    m_story_audio->live_catalog = std::move(catalog);
    m_story_audio->stable_ids = std::move(ids);
    if (m_content != nullptr) {
        m_catalog_view = bof3::core::CatalogView(*m_content, m_story_audio->live_catalog, &m_story_audio->stable_ids);
    } else {
        m_catalog_view = bof3::core::CatalogView(m_story_audio->live_catalog, &m_story_audio->stable_ids);
    }

    m_story_audio->dragons = party::DragonCatalog{};
    m_story_audio->dragons.HydrateFromCatalog(m_catalog_view);
    m_story_audio->masters = party::MasterRoster{};
    m_story_audio->masters.HydrateFromCatalog(m_catalog_view);

    m_story_audio->bosses.Clear();
    story::boss::RegisterAllBosses(m_story_audio->bosses);
    story::boss::HydrateFromCatalog(m_story_audio->bosses, m_story_audio->live_catalog, &m_story_audio->stable_ids);

    m_story_audio->bmagic.Clear();
    story::spells::RegisterAllSpells(m_story_audio->bmagic);
    story::spells::HydrateFromCatalog(m_story_audio->bmagic, m_story_audio->live_catalog, &m_story_audio->stable_ids);
}

void SceneHost::SyncLivePrototypesFromLuau(const sim::PrototypeDb& db) {
    bof3::core::StableIdRegistry updated_ids = m_story_audio->stable_ids;
    updated_ids.RegisterFromCatalog(db);
    CommitLiveCatalog(db, std::move(updated_ids));

    for (const CharacterId cid : m_roster.active_members) {
        if (auto* ch = m_roster.Find(cid); ch != nullptr) {
            party::MasterRoster::RemoveSecondaryMods(*ch);
            m_story_audio->masters.ApplySecondaryMods(*ch);
            (void)m_roster.RecomputeStats(cid);
        }
    }

    if (auto* battle = std::get_if<BattleScene>(&m_scene)) {
        for (usize i = 0u; i < battle->enemies.size() && i < battle->enemy_defs.size(); ++i) {
            const Enemy updated = m_catalog_view.OverlayEnemy(battle->enemy_defs[i]);
            battle->enemy_defs[i] = updated;
            if (auto* eb = battle->roster.Find(battle->enemies[i]); eb != nullptr) {
                eb->base.max_hp = std::max<i64>(1, updated.hp);
                eb->base.max_ap = std::max<i64>(0, updated.ap);
                eb->base.power = updated.pwr;
                eb->base.defense = updated.def;
                eb->base.agility = updated.agl;
                eb->base.intelligence = updated.intellect;
                eb->stats.max_hp = eb->base.max_hp;
                eb->stats.max_ap = eb->base.max_ap;
                eb->stats.power = eb->base.power;
                eb->stats.defense = eb->base.defense;
                eb->stats.agility = eb->base.agility;
                eb->stats.intelligence = eb->base.intelligence;
                if (eb->vitals.hp > eb->stats.max_hp) eb->vitals.hp = eb->stats.max_hp;
            }
        }
    }

    if (auto* shop = std::get_if<ShopScene>(&m_scene); shop != nullptr && m_content != nullptr) {
        shop->controller.SetCatalog(&m_catalog_view);
        shop->controller.SetTab(shop->controller.ActiveTab(), *m_content);
    }

    EnforceRuntimeRuleLimits();
}

void SceneHost::HydrateCatalogSubsystems() {
    sim::PrototypeDb baseline{};
    bof3::core::StableIdRegistry ids{};
    BuildRetailBaselineCatalog(baseline, ids);
    CommitLiveCatalog(std::move(baseline), std::move(ids));
}

void SceneHost::HydrateDefaultSpuBank() {
    if (m_spu_bank_loaded) return;
    // Upload a finite one-shot 16-byte PS1 ADPCM impulse block at address 0x0000 (shift=0, filter=0, end=0x01)
    // so headless/SPU-only fallback produces brief non-zero PCM without an infinite sustaining drone.
    constexpr std::array<u8, audio::kAdpcmBlockBytes> kDefaultAdpcmBlock{
        0x00u, 0x01u, 0x36u, 0x67u, 0x76u, 0x63u, 0x0Du, 0xA9u, 0x9Au, 0xADu, 0x03u, 0x67u, 0x76u, 0x30u, 0xDAu, 0x9Au,
    };
    m_story_audio->spu_synth.UploadRam(0u, std::as_bytes(std::span<const u8>{kDefaultAdpcmBlock}));
    m_spu_bank_loaded = true;
}

void SceneHost::InitializeModdingAndAudio(const sdk::HostServiceTable* services) {
    if (!m_rules_registered) {
        bof3::core::RegisterLuauRulePipelines(m_runtime.Rules());
        m_rules_registered = true;
    }
    BootstrapLuauModsFromVfs(services);
    HydrateDefaultSpuBank();
    if (!m_spu_attached && sdk::SupportsAudio(services)) {
        const sdk::HostServices host_svc{services};
        m_spu_attached = host_svc.Audio().AttachSynth("bof3_spu", &ShellSpuSynthCallback, &m_story_audio->spu_synth);
    }
    SyncAudioMix();
}

void SceneHost::ApplyZoneEncounterRate(FieldScene& field, const FieldMap& area, Vec2 pos) noexcept {
    constexpr f64 kEncounterDividend = 256.0;
    constexpr u32 kMinEncounterSteps = 8u;
    constexpr u32 kMaxEncounterSteps = 48u;
    const MusicZone* zone = area.Zone(pos);
    const u32 rate = (zone != nullptr && !area.units.empty()) ? zone->encounter_rate : 0u;
    f64 effective_rate = static_cast<f64>(rate);
    const auto active_rules = bof3::core::CurrentActiveRules();
    const bool has_rules = active_rules.rules != nullptr;
    if (rate > 0u && has_rules) {
        const auto ruled = bof3::core::EvaluateLuauRule(active_rules.rules, ::core::StrID{"field.encounter_rate"},
                                                        effective_rate, area.area_id);
        effective_rate = ruled.cancelled ? 0.0 : std::max(0.0, ruled.value);
    }
    const u32 quant_rate = static_cast<u32>(std::llround(effective_rate));
    if (!has_rules && quant_rate == field.active_encounter_rate) return;
    if (has_rules && quant_rate == field.active_encounter_rate && quant_rate == rate) return;
    field.active_encounter_rate = quant_rate;
    if (effective_rate <= 0.0) {
        field.controller.SetEncounterZone(0u, 0u, false);
        return;
    }
    const u32 computed =
        static_cast<u32>(std::max<i64>(1, static_cast<i64>(std::llround(kEncounterDividend / effective_rate))));
    const u32 base = std::clamp(computed, kMinEncounterSteps, kMaxEncounterSteps);
    field.controller.SetEncounterZone(base, base / 2u, false);
}

void SceneHost::PlayAreaMusic(const FieldMap& area, Vec2 pos) noexcept {
    if (!sdk::SupportsAudio(m_services) || m_services->audio->play_music == nullptr) return;
    const MusicZone* zone = area.Zone(pos);
    if (zone == nullptr) return;
    const u32 score_idx = zone->Track(m_story, area.initial_chapter);
    u64 track_id = score_idx;
    if (m_content != nullptr && score_idx > 0u && score_idx <= m_content->score_media_ids.size()) {
        track_id = m_content->score_media_ids[score_idx - 1u];
    }
    if (track_id != 0u && track_id != m_active_music_track) {
        (void)m_services->audio->play_music(m_services->host, track_id, 1.0f, true);
        m_active_music_track = track_id;
    }
}

void SceneHost::CloseVideoStream(const sdk::HostServiceTable* services) noexcept {
    if (m_video_stream == 0u) return;
    if (sdk::SupportsVideo(services) && services->video->close != nullptr) {
        services->video->close(services->host, m_video_stream);
    }
    m_video_stream = 0u;
}

void SceneHost::LoadFieldAreaData(FieldScene& field, Opt<Vec3> explicit_spawn) {
    m_current_area = nullptr;
    m_current_area_index = field.area_id;
    const void* active_host = m_services != nullptr ? m_services->host : nullptr;
    auto& render = m_render_subhost->scratch;
    if (render.uploaded_services_host != nullptr &&
        (render.uploaded_services_host != active_host || render.uploaded_content_ptr != m_content)) {
        render.ClearTextureCache();
        m_render_subhost->ui_presenter.Unload(m_services);
    }

    if (IsDevRoomArea(field.area_id)) {
        if (m_dev_room_map.width == 0u) BuildDevRoomFieldMap(m_dev_room_map);
        m_current_area = &m_dev_room_map;
        field.area_slug = Str{kDevRoomAreaSlug};
        const Vec3 final_spawn = explicit_spawn.value_or(kDevRoomHubSpawn);
        field.controller.SetPrecisionPolicy(m_precision);
        field.controller.LoadArea(*m_current_area, final_spawn, 0u);
        field.active_encounter_rate = 0u;
        field.setup_records_executed = 0u;
        return;
    }

    if (m_content != nullptr) {
        u32 area_idx = field.area_id;
        if (const auto found = m_content->FindAreaIndex(field.area_slug); found.has_value()) {
            area_idx = *found;
        }
        Str err{};
        if (m_area_cache.GetOrLoad(*m_content, area_idx, &err) != nullptr) {
            m_current_area_index = area_idx;
            m_area_cache.PrefetchNeighbors(*m_content, area_idx);
            m_current_area = m_area_cache.Find(area_idx);
            if (m_current_area != nullptr && !m_current_area->area_id.empty()) {
                field.area_slug = m_current_area->area_id;
            }
        } else if (!err.empty()) {
            m_status_banner = err;
        }
    }

    if (m_current_area == nullptr) {
        constexpr u32 kFallbackAreaDim = 16u;
        constexpr usize kFallbackCells = usize{kFallbackAreaDim} * kFallbackAreaDim;
        m_fallback_area = {};
        m_fallback_area.area_id = field.area_slug;
        m_fallback_area.width = kFallbackAreaDim;
        m_fallback_area.height = kFallbackAreaDim;
        m_fallback_area.cell_flags.assign(kFallbackCells, CellFlags::None);
        m_fallback_area.cell_codes.assign(kFallbackCells, 0u);
        m_fallback_area.corner_heights.assign(kFallbackCells, {0.0f, 0.0f, 0.0f, 0.0f});
        m_current_area = &m_fallback_area;
    }

    Opt<Vec2> spawn_xz{};
    if (explicit_spawn.has_value()) {
        spawn_xz = Vec2{explicit_spawn->x, explicit_spawn->z};
    }
    const auto sp = bof3::core::AreaCache::ResolveRetailSpawn(*m_current_area, spawn_xz, 0u, m_precision);
    const Vec3 final_spawn = explicit_spawn.value_or(Vec3{sp.xz.x, sp.height, sp.xz.y});
    field.controller.SetPrecisionPolicy(m_precision);
    field.controller.LoadArea(*m_current_area, final_spawn, sp.direction);

    ExecuteAreaSetupLists(field, *m_current_area, m_scene_number, m_scene_step, m_flags, m_scenario_state);

    if (const auto* area_prog = m_story_audio->areas.Find(field.area_id); area_prog != nullptr) {
        story::AreaScriptContext actx{};
        actx.area_id = field.area_id;
        actx.prim_emitter = &m_render_subhost->scratch.emitter;
        area_prog->Enter(actx);
    }

    PlayAreaMusic(*m_current_area, {final_spawn.x, final_spawn.z});
    const bof3::core::ScopedActiveRules active_rules{&m_runtime.Rules(),
                                                     m_enhanced.vanilla_caps || m_scaling_state.vanilla_caps};
    ApplyZoneEncounterRate(field, *m_current_area, {final_spawn.x, final_spawn.z});
}

} // namespace bof3::scene
