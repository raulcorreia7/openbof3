#include <bof3/schema/cooked_content.hpp>

#include "world/world_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <vector>

namespace bof3 {
using namespace core::literals;

namespace detail {
namespace {

constexpr u8 kClassicStyleCount = 4u;
constexpr f32 kDegToRad = math::kPi / 180.0f;
constexpr f32 kModNoticeTtlSec = 3.0f;
constexpr usize kMaxModScriptBytes = 1024u * 1024u;
constexpr usize kMaxManifestBytes = 64u * 1024u;
constexpr usize kMaxCookedChunkBytes = 64u * 1024u * 1024u;
constexpr usize kMaxCookedAreaBytes = 32u * 1024u * 1024u;
constexpr usize kStateHeaderWords = 3u;
constexpr StrView kModManifestPath{"packs/manifest.txt"};
constexpr StrView kScriptDataPath{"scripts/data.luau"};
constexpr StrView kScriptDataUpdatesPath{"scripts/data-updates.luau"};
constexpr StrView kScriptDataFinalPath{"scripts/data-final-fixes.luau"};
constexpr StrView kScriptControlPath{"scripts/control.luau"};

struct VfsCookedAreaSource {
    const openbof::HostServiceTable* services = nullptr;
};

[[nodiscard]] bool ReadVfsBytes(const openbof::HostServiceTable* services, StrView path, usize max_bytes,
                                std::vector<byte>& out) {
    out.clear();
    if (!openbof::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return false;
    }
    const Str path_str{path};
    openbof::FileStat info{};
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

[[nodiscard]] bool LoadCookedImages(const openbof::HostServiceTable* services, StrView path,
                                    std::vector<sim::RenderImage>& target, std::vector<byte>& buf) {
    if (!ReadVfsBytes(services, path, kMaxCookedChunkBytes, buf)) return true;
    auto decoded = DecodeRenderImageTable(buf);
    if (!decoded) return false;
    target = std::move(*decoded);
    return true;
}

[[nodiscard]] bool LoadCookedEnemyAnims(const openbof::HostServiceTable* services, u32 shard_count,
                                        std::vector<BattleAnimation>& target, std::vector<byte>& buf) {
    for (u32 i = 0u; i < shard_count; ++i) {
        if (!ReadVfsBytes(services, CookedEnemyAnimShardPath(i), kMaxCookedChunkBytes, buf)) return false;
        if (!DecodeBattleAnimationShard(buf, target)) return false;
    }
    return true;
}

[[nodiscard]] bool AttachCookedContentFromVfs(const openbof::HostServiceTable* services, GameContext& ctx) {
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
    if (!LoadCookedEnemyAnims(services, hdr->enemy_anim_shard_count, cooked->enemy_animations, buf)) return false;
    auto source = std::make_shared<VfsCookedAreaSource>(VfsCookedAreaSource{services});
    cooked->area_source_ctx = source.get();
    cooked->load_area_fn = &LoadCookedAreaFromVfsThunk;
    cooked->area_source = std::move(source);
    ctx.cooked_content = std::move(cooked);
    ctx.content = ctx.cooked_content.get();
    return true;
}

[[nodiscard]] bool ReadVfsText(const openbof::HostServiceTable* services, StrView path, usize max_bytes, Str& out) {
    out.clear();
    if (!openbof::SupportsVFS(services) || services->vfs->stat_file == nullptr || services->vfs->read_file == nullptr) {
        return false;
    }
    const Str path_str{path};
    openbof::FileStat info{};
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

[[nodiscard]] sim::ModScriptSet ProbeModPack(const openbof::HostServiceTable* services, StrView mod_id,
                                             StrView prefix) {
    sim::ModScriptSet set{};
    set.mod_id = Str{mod_id};
    const Str base = prefix.empty() ? Str{} : (Str{prefix} + "/");
    (void)ReadVfsText(services, base + Str{kScriptDataPath}, kMaxModScriptBytes, set.data_luau);
    (void)ReadVfsText(services, base + Str{kScriptDataUpdatesPath}, kMaxModScriptBytes, set.data_updates_luau);
    (void)ReadVfsText(services, base + Str{kScriptDataFinalPath}, kMaxModScriptBytes, set.data_final_fixes_luau);
    (void)ReadVfsText(services, base + Str{kScriptControlPath}, kMaxModScriptBytes, set.control_luau);
    return set;
}

[[nodiscard]] bool HasAnyScript(const sim::ModScriptSet& set) noexcept {
    return !set.data_luau.empty() || !set.data_updates_luau.empty() || !set.data_final_fixes_luau.empty() ||
           !set.control_luau.empty();
}

[[nodiscard]] StrView TrimLine(StrView line) noexcept {
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t' || line.front() == '\r')) {
        line.remove_prefix(1u);
    }
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r')) {
        line.remove_suffix(1u);
    }
    return line;
}

[[nodiscard]] std::vector<Enemy> CollectEncounterEnemies(const FieldMap& area, u32 encounter_slot, bool scripted) {
    std::vector<Enemy> enemies;
    const bool use_scripted = scripted || area.formations.empty();
    const auto& pool = use_scripted ? area.scripted_formations : area.formations;
    if (pool.empty()) return enemies;
    const auto& form = pool[encounter_slot % pool.size()];
    for (const u32 idx : form) {
        if (idx < area.units.size()) enemies.push_back(area.units[idx]);
    }
    return enemies;
}

void EnsureLeaderEntity(sim::SimWorld& world, GameContext& ctx) {
    if (ctx.leader != entt::null) return;
    ctx.leader = world.Registry().create();
    world.Registry().emplace<Transform3D>(ctx.leader);
    world.Registry().emplace<LeaderTag>(ctx.leader);
    world.Registry().emplace<PartyTrail>(ctx.leader);
}

void InitLuauRuntime(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                     const std::function<void(GameMode)>& transition_mode) {
    scr.luau = std::make_unique<scripting::LuauRuntime>(world, ctx, ctx.content);
    scripting::RuntimeHooks hooks{};
    hooks.on_set_mode = transition_mode;
    hooks.on_warp = [&world, &ctx, &scr](u32 area_index, Vec2 spawn, bool push_return) {
        if (push_return) {
            auto& s = ctx.session;
            s.return_point = {s.current_area_index, {s.player_position.x, s.player_position.z}};
        }
        EnterFieldArea(world, ctx, scr, area_index, spawn);
    };
    hooks.on_start_battle = [&world, &ctx, &scr, transition_mode](u32, u32 encounter_slot, bool scripted) {
        if (StartBattleFromField(world, ctx, scr, encounter_slot, scripted, false, false)) {
            transition_mode(GameMode::Battle);
        }
    };
    hooks.on_open_shop = [&ctx, &scr, transition_mode](u32 store_index) {
        if (ctx.content == nullptr) return;
        scr.shop.Open(store_index, *ctx.content, {}, &scr.menu_bus);
        ctx.session.return_mode = ctx.session.mode;
        transition_mode(GameMode::Shop);
    };
    hooks.on_play_music = [&ctx, &scr](StrView, i32 track) {
        const u32 score_idx = static_cast<u32>(std::max<i32>(0, track));
        if (ctx.content != nullptr && track >= 0) {
            (void)scr.sound.PlayBgmScore(*ctx.content, score_idx, 1.0f, true, 0u, ctx.services);
            return;
        }
        (void)scr.sound.PlayBgm(score_idx, 1.0f, true, 0u, ctx.services);
    };
    hooks.on_notify = [&ctx, &scr](StrView message) {
        scr.hud.QueueNotice(0u, "Mod", message, kModNoticeTtlSec);
        ctx.session.status_banner.assign(message.data(), message.size());
    };
    scr.luau->SetHooks(std::move(hooks));
}

void InitializeSessionState(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr,
                            const std::function<void(GameMode)>& transition_mode) {
    systems::RegisterStatReactors(world.Registry());
    scr.battle.AttachInventory(&ctx.inventory);
    if (ctx.content != nullptr) {
        scr.fishing.LoadFromContent(*ctx.content);
        scr.fairy_village.LoadFromContent(*ctx.content);
        scr.battle.Masters().HydrateFromCatalog(ctx.content->catalog);
    }
    (void)SpawnPartyFromCatalog(world, ctx, Vec3{0.0f});
    EnsureLeaderEntity(world, ctx);
    scr.opening.Reset(ctx.session.hero_name, true);
    scr.overlay.SyncFromConfig(ctx.session.config);
    ctx.session.mode = GameMode::Title;
    ctx.session.title_state = 0u;
    scr.orbit_camera.Reset(static_cast<i32>(kDefaultCameraYawDeg), Vec3{0.0f});
    InitLuauRuntime(world, ctx, scr, transition_mode);
}

void AttachContentFromVfs(const openbof::HostServiceTable* services, GameContext& ctx) {
    if (!openbof::SupportsVFS(services)) return;
    if (services->vfs->get_content != nullptr) {
        u64 schema = 0u;
        const void* raw = nullptr;
        if (services->vfs->get_content(services->host, &schema, &raw) && schema == GameContent::kSchema) {
            ctx.content = static_cast<const GameContent*>(raw);
            return;
        }
    }
    if (ctx.cooked_content) {
        ctx.content = ctx.cooked_content.get();
        RefreshCookedVfsServices(ctx, services);
        return;
    }
    (void)AttachCookedContentFromVfs(services, ctx);
}

void OpenDialogueForEvent(const DialogueStarted& ev, GameContext& ctx, Game::ScreenState& scr,
                          const std::function<void(GameMode)>& transition_mode) {
    if (scr.dialogue.Active()) return;
    auto& s = ctx.session;
    DialogueScriptRequest req{};
    req.area_index = ev.area_index;
    req.message_index = ev.message_index;
    req.text_key = "field.msg." + std::to_string(ev.message_index);
    req.fallback_text = "Message " + std::to_string(ev.message_index);
    if (ev.area_index == kSystemMessageAreaSentinel) {
        if (ctx.content != nullptr && ev.message_index < ctx.content->system_messages.size() &&
            !ctx.content->system_messages[ev.message_index].empty()) {
            req.fallback_text = ctx.content->system_messages[ev.message_index];
        }
    } else if (const FieldMap* area = ctx.areas.Find(ev.area_index); area != nullptr) {
        if (ev.message_index < area->messages.size() && !area->messages[ev.message_index].empty()) {
            req.fallback_text = area->messages[ev.message_index];
        }
        if (ev.message_index < area->message_choices.size()) req.choices = area->message_choices[ev.message_index];
    }
    DialogueTokens tokens{};
    tokens.hero_name = s.hero_name;
    scr.dialogue.Open(req, tokens, nullptr, &scr.menu_bus);
    scr.story_game_request = domain::scenario::kRequestMessage;
    s.return_mode = s.mode;
    transition_mode(GameMode::Dialogue);
}

} // namespace

openbof::ColorRGBA ToEngineColor(Vec4 c) noexcept {
    const auto safe = [](f32 v) { return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 1.0f; };
    return {safe(c.x), safe(c.y), safe(c.z), safe(c.w)};
}

WindowSkin ActiveSkin(const SessionConfig& cfg) noexcept {
    const auto mode = cfg.window_style >= kClassicStyleCount ? WindowFrameMode::Ornate : WindowFrameMode::Classic;
    return {static_cast<u8>(cfg.window_style % kClassicStyleCount), mode, cfg.window_clut};
}

StrView LookupCanonicalSlug(u32 character_id, StrView fallback) noexcept {
    for (const auto& spec : kCanonicalPartySpecs) {
        if (spec.character_id == character_id) return spec.slug;
    }
    return fallback;
}

bool SaveCurrentSlot(GameContext& ctx, Game::ScreenState& scr, const entt::registry& reg, u32 slot) {
    if (scr.luau) scr.luau->PersistModSaves();
    const SaveSnapshot snap = CaptureSnapshot(ctx, reg);
    if (!SaveToArchive(scr.save_archive, slot, snap, &scr.menu_bus)) return false;
    ++ctx.session.save_count;
    ctx.session.status_banner = "Saved slot " + std::to_string(slot);
    return true;
}

bool LoadCurrentSlot(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 slot) {
    const auto loaded = LoadFromArchive(scr.save_archive, slot, &scr.menu_bus);
    if (!loaded) return false;
    RestoreSnapshot(*loaded, ctx, world.Registry());
    if (scr.luau) scr.luau->RestoreModSaves();
    EnterFieldArea(world, ctx, scr, ctx.session.current_area_index,
                   Vec2{ctx.session.player_position.x, ctx.session.player_position.z});
    ctx.session.status_banner = "Loaded slot " + std::to_string(slot);
    return true;
}

bool StartBattleFromField(sim::SimWorld& world, GameContext& ctx, Game::ScreenState& scr, u32 encounter_slot,
                          bool scripted, bool preemptive, bool ambush) {
    const FieldMap* area = ctx.areas.Find(ctx.session.current_area_index);
    if (area == nullptr) return false;
    const std::vector<Enemy> enemies = CollectEncounterEnemies(*area, encounter_slot, scripted);
    if (enemies.empty()) return false;

    std::vector<StrView> slugs;
    for (const entt::entity member : ctx.party.active_members) {
        if (const auto* id = world.Registry().try_get<CharacterIdentity>(member)) {
            slugs.push_back(LookupCanonicalSlug(id->character_id, StrView{id->name.data()}));
        }
    }
    BattleSetup setup{};
    setup.area_index = ctx.session.current_area_index;
    setup.encounter_slot = encounter_slot;
    setup.field_origin = ctx.session.player_position;
    setup.field_yaw_rad = scr.orbit_camera.CurrentYawDegrees() * kDegToRad;
    setup.scripted = scripted;
    setup.preemptive = preemptive;
    setup.ambush = ambush;
    setup.options.rng_mode = ctx.session.config.rng_mode == 0u ? sim::RngMode::Original
                                                               : static_cast<sim::RngMode>(ctx.session.config.rng_mode);
    setup.options.vanilla_caps = ctx.session.config.vanilla_caps;
    setup.party_entities = ctx.party.active_members;
    setup.party_slugs = slugs;
    setup.enemies = enemies;
    scr.battle.AttachInventory(&ctx.inventory);
    scr.battle.Enter(world.Registry(), ctx.content, area, setup, &world.EventsBus());
    if (ctx.content != nullptr) {
        (void)scr.sound.PlayBattleBgm(*ctx.content, encounter_slot, 1.0f, true, audio::SoundEngine::kDefaultFadeMs,
                                      ctx.services);
    }
    return true;
}

void LoadVfsModPacks(const openbof::HostServiceTable* services, GameContext& ctx, Game::ScreenState& scr) {
    if (!scr.luau || !openbof::SupportsVFS(services)) return;
    std::vector<sim::ModScriptSet> packs;
    Str manifest;
    if (ReadVfsText(services, kModManifestPath, kMaxManifestBytes, manifest)) {
        usize start = 0u;
        while (start < manifest.size()) {
            const usize nl = manifest.find('\n', start);
            const usize end = nl == Str::npos ? manifest.size() : nl;
            const StrView slug = TrimLine(StrView{manifest}.substr(start, end - start));
            start = nl == Str::npos ? manifest.size() : (nl + 1u);
            if (slug.empty() || slug.front() == '#') continue;
            sim::ModScriptSet pack = ProbeModPack(services, slug, "packs/" + Str{slug});
            if (HasAnyScript(pack)) packs.push_back(std::move(pack));
        }
    }
    if (packs.empty()) {
        sim::ModScriptSet root_pack = ProbeModPack(services, "vfs_root", {});
        if (HasAnyScript(root_pack)) packs.push_back(std::move(root_pack));
    }
    if (!packs.empty()) {
        if (const auto loaded = scr.luau->LoadMods(packs); !loaded) {
            ctx.session.status_banner = "mod load failed: " + loaded.error().message;
        }
    }
}

void RefreshCookedVfsServices(GameContext& ctx, const openbof::HostServiceTable* services) noexcept {
    if (!ctx.cooked_content || ctx.cooked_content->load_area_fn != &LoadCookedAreaFromVfsThunk ||
        ctx.cooked_content->area_source_ctx == nullptr) {
        return;
    }
    static_cast<VfsCookedAreaSource*>(ctx.cooked_content->area_source_ctx)->services = services;
}

} // namespace detail

Game::Game() : m_screens(std::make_unique<ScreenState>()) {
    m_world.Registry().ctx().emplace<GameContext>();
}

Game::~Game() = default;

GameContext& Game::Context() noexcept {
    return *m_world.Registry().ctx().find<GameContext>();
}

const GameContext& Game::Context() const noexcept {
    return *m_world.Registry().ctx().find<GameContext>();
}

bool Game::Load(const openbof::HostServiceTable* services, bool reload) {
    auto& ctx = Context();
    ctx.services = services;
    auto& scr = *m_screens;
    scr.sound.AttachServices(services);
    detail::AttachContentFromVfs(services, ctx);
    detail::RefreshCookedVfsServices(ctx, services);
    if (reload) ++ctx.session.reload_count;
    if (!m_initialized) {
        detail::InitializeSessionState(m_world, ctx, scr, [this](GameMode next) { TransitionMode(next); });
        detail::LoadVfsModPacks(services, ctx, scr);
        RegisterSystems();
        m_initialized = true;
    }
    detail::EmitHud(services, ctx, scr);
    return true;
}

void Game::Quiesce(const openbof::HostServiceTable*, bool) noexcept {}

void Game::Unload(const openbof::HostServiceTable*, bool) noexcept {
    m_screens->luau.reset();
    m_screens->area_presenter.ClearCache();
    m_screens->uploaded_image_stamps.clear();
    m_screens->subscriptions.DisconnectAll();
}

void Game::RegisterSystems() {
    auto& sched = m_world.Scheduler();
    sched.RegisterSystem(sim::SimPhase::Input, "bof3.input"_id, [this](entt::registry&, f64 dt) { StepInput(dt); });
    sched.RegisterSystem(sim::SimPhase::PreSim, "bof3.presim"_id, [this](entt::registry&, f64 dt) { StepPreSim(dt); });
    sched.RegisterSystem(sim::SimPhase::Sim, "bof3.sim"_id, [this](entt::registry&, f64 dt) { StepSim(dt); });
    sched.RegisterSystem(sim::SimPhase::PostSim, "bof3.postsim"_id,
                         [this](entt::registry&, f64 dt) { StepPostSim(dt); });
    sched.RegisterSystem(sim::SimPhase::RenderPrep, "bof3.cleanup"_id,
                         [this](entt::registry&, f64 dt) { StepCleanup(dt); });

    auto& bus = m_world.EventsBus();
    auto& scr = *m_screens;
    scr.subscriptions.Add(bus.Subscribe<AreaRequested>([this](const AreaRequested& ev) {
        if (ev.push_return) {
            auto& s = Context().session;
            s.return_point = {s.current_area_index, {s.player_position.x, s.player_position.z}};
        }
        detail::EnterFieldArea(m_world, Context(), *m_screens, ev.area_index, ev.spawn);
    }));
    scr.subscriptions.Add(bus.Subscribe<BattleStarted>([this](const BattleStarted& ev) {
        if (Context().session.mode == GameMode::Battle) return;
        if (detail::StartBattleFromField(m_world, Context(), *m_screens, ev.encounter_slot, ev.scripted, ev.preemptive,
                                         ev.ambush)) {
            TransitionMode(GameMode::Battle);
        }
    }));
    scr.subscriptions.Add(bus.Subscribe<ShopOpened>([this](const ShopOpened& ev) {
        if (Context().content == nullptr) return;
        m_screens->shop.Open(ev.store_index, *Context().content, {}, &m_screens->menu_bus);
        Context().session.return_mode = Context().session.mode;
        TransitionMode(GameMode::Shop);
    }));
    scr.subscriptions.Add(bus.Subscribe<InnRested>(
        [this](const InnRested&) { InnService::RestoreAllMembers(m_world.Registry(), Context().party); }));
    scr.subscriptions.Add(bus.Subscribe<CampEntered>([this](const CampEntered& ev) {
        m_screens->camp.Enter(ev.area_index, m_world.Registry(), Context().party, &m_screens->menu_bus);
        Context().session.return_mode = Context().session.mode;
        TransitionMode(GameMode::Camp);
    }));
    scr.subscriptions.Add(bus.Subscribe<DialogueStarted>([this](const DialogueStarted& ev) {
        detail::OpenDialogueForEvent(ev, Context(), *m_screens, [this](GameMode next) { TransitionMode(next); });
    }));
    scr.subscriptions.Add(bus.Subscribe<DragonTransformed>(
        [this](const DragonTransformed& ev) { m_screens->battle.HandleDragonTransformed(m_world.Registry(), ev); }));
    scr.subscriptions.Add(bus.Subscribe<WorldMapEntered>([this](const WorldMapEntered& ev) {
        if (Context().content == nullptr) return;
        m_screens->world_map.Enter(ev.from_area, Context().content->world_map, &m_screens->menu_bus);
        TransitionMode(GameMode::WorldMap);
    }));
}

void Game::TransitionMode(GameMode next) {
    auto& s = Context().session;
    if (s.mode == next) return;
    const GameMode prev = s.mode;
    s.mode = next;
    ++s.camera_cut_epoch;
    m_world.EventsBus().Emit<ModeChanged>(prev, next);
}

usize Game::Serialize(std::vector<byte>& out) const {
    const auto& s = Context().session;
    const u32 magic = detail::kStateMagic;
    const u32 mode = static_cast<u32>(s.mode);
    const u32 name_len = static_cast<u32>(s.hero_name.size());
    out.resize(sizeof(magic) + sizeof(mode) + sizeof(s.tick_count) + sizeof(s.current_area_index) +
               sizeof(s.player_position) + sizeof(s.camera_yaw_deg) + sizeof(name_len) + name_len);
    byte* p = out.data();
    const auto put = [&](const void* src, usize n) {
        std::memcpy(p, src, n);
        p += n;
    };
    put(&magic, sizeof(magic));
    put(&mode, sizeof(mode));
    put(&s.tick_count, sizeof(s.tick_count));
    put(&s.current_area_index, sizeof(s.current_area_index));
    put(&s.player_position, sizeof(s.player_position));
    put(&s.camera_yaw_deg, sizeof(s.camera_yaw_deg));
    put(&name_len, sizeof(name_len));
    if (name_len > 0u) put(s.hero_name.data(), name_len);
    return out.size();
}

bool Game::Deserialize(ByteSpan data) {
    auto& s = Context().session;
    const usize header_size = sizeof(u32) * detail::kStateHeaderWords + sizeof(u64) + sizeof(Vec3) + sizeof(f32);
    if (data.size() < header_size) return false;
    const byte* p = data.data();
    const auto get = [&](void* dst, usize n) {
        std::memcpy(dst, p, n);
        p += n;
    };
    u32 magic = 0u;
    u32 mode = 0u;
    u32 name_len = 0u;
    get(&magic, sizeof(magic));
    if (magic != detail::kStateMagic) return false;
    get(&mode, sizeof(mode));
    get(&s.tick_count, sizeof(s.tick_count));
    get(&s.current_area_index, sizeof(s.current_area_index));
    get(&s.player_position, sizeof(s.player_position));
    get(&s.camera_yaw_deg, sizeof(s.camera_yaw_deg));
    get(&name_len, sizeof(name_len));
    if (header_size + name_len > data.size()) return false;
    if (name_len > 0u) s.hero_name.assign(reinterpret_cast<const char*>(p), name_len);
    s.mode = static_cast<GameMode>(std::min<u32>(mode, static_cast<u32>(GameMode::Ending)));
    auto& ctx = Context();
    if (ctx.content != nullptr && (s.mode == GameMode::Field || s.mode == GameMode::Battle)) {
        detail::EnterFieldArea(m_world, ctx, *m_screens, s.current_area_index,
                               Vec2{s.player_position.x, s.player_position.z});
    }
    return true;
}

} // namespace bof3
