#include "runtime.hpp"

#include <algorithm>
#include <cstring>

namespace bof3 {
namespace {

constexpr u32 kReloadMagic = 0x424f4652u; // "BOFR"
constexpr u32 kReloadVersion = 5u;
constexpr u8 kMessageSpeedCount = 3u;
constexpr u8 kWindowStyleCount = 4u;
constexpr u8 kWindowClutCount = 4u;
constexpr u8 kFlagAiDirector = 1u << 0u;
constexpr u8 kFlagEnemyScaling = 1u << 1u;
constexpr u8 kFlagTriggers = 1u << 2u;
constexpr u8 kFlagPersonalActions = 1u << 3u;
constexpr u8 kFlagDialogue = 1u << 4u;
constexpr u8 kFlagPostBattleRecovery = 1u << 5u;
constexpr u8 kFlagModernBattleRules = 1u << 6u;
constexpr u8 kFlagConfigReturnCamp = 1u << 7u;
constexpr u8 kExtraFlagUiBridge = 1u << 0u;
constexpr u8 kExtraFlagMovies = 1u << 1u;
constexpr u8 kExtraFlagAudioCues = 1u << 2u;
constexpr u8 kExtraFlagUiThemeModern = 1u << 3u;

struct ReloadHeader {
    u32 magic = kReloadMagic;
    u32 version = kReloadVersion;
    u8 mode = 0u;
    u8 message_speed = 1u;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    u8 mono_sound = 0u;
    u8 autorun = 0u;
    u8 controller_preset = 0u;
    u8 feature_bits = 0u;
    u8 recovery_mode = 0u;
    u8 leader_form = 0u;
    u8 extra_feature_bits = 0u;
    u8 reserved = 0u;
    u32 area_index = 0u;
    u32 scene_id = 0u;
    u32 scene_step = 0u;
    u32 encounters_won = 0u;
    i64 currency = 0;
    u64 tick_count = 0u;
    u64 reload_count = 0u;
    f64 sim_seconds = 0.0;
    f32 cam_tx = 0.0f;
    f32 cam_ty = 0.0f;
    f32 cam_tz = 0.0f;
    f32 cam_yaw = kDefaultFieldCameraYawRad;
    u32 name_len = 0u;
    u32 save_slot_count = 0u;
};

[[nodiscard]] u8 PackFeatureBits(const RuntimeFeatureFlags& flags, bool return_camp) noexcept {
    u8 bits = 0u;
    if (flags.enable_ai_director) bits |= kFlagAiDirector;
    if (flags.enable_enemy_scaling) bits |= kFlagEnemyScaling;
    if (flags.enable_triggers) bits |= kFlagTriggers;
    if (flags.enable_personal_actions) bits |= kFlagPersonalActions;
    if (flags.enable_dialogue) bits |= kFlagDialogue;
    if (flags.enable_post_battle_recovery) bits |= kFlagPostBattleRecovery;
    if (flags.use_modern_battle_rules) bits |= kFlagModernBattleRules;
    if (return_camp) bits |= kFlagConfigReturnCamp;
    return bits;
}

void UnpackFeatureBits(u8 bits, RuntimeFeatureFlags& flags, bool& return_camp) noexcept {
    flags.enable_ai_director = (bits & kFlagAiDirector) != 0u;
    flags.enable_enemy_scaling = (bits & kFlagEnemyScaling) != 0u;
    flags.enable_triggers = (bits & kFlagTriggers) != 0u;
    flags.enable_personal_actions = (bits & kFlagPersonalActions) != 0u;
    flags.enable_dialogue = (bits & kFlagDialogue) != 0u;
    flags.enable_post_battle_recovery = (bits & kFlagPostBattleRecovery) != 0u;
    flags.use_modern_battle_rules = (bits & kFlagModernBattleRules) != 0u;
    return_camp = (bits & kFlagConfigReturnCamp) != 0u;
}

[[nodiscard]] u8 PackExtraFeatureBits(const RuntimeFeatureFlags& flags, UiThemeMode theme) noexcept {
    u8 bits = 0u;
    if (flags.enable_ui_bridge) bits |= kExtraFlagUiBridge;
    if (flags.enable_movies) bits |= kExtraFlagMovies;
    if (flags.enable_audio_cues) bits |= kExtraFlagAudioCues;
    if (theme == UiThemeMode::Modern) bits |= kExtraFlagUiThemeModern;
    return bits;
}

void UnpackExtraFeatureBits(u8 bits, RuntimeFeatureFlags& flags, UiThemeMode& theme) noexcept {
    flags.enable_ui_bridge = (bits & kExtraFlagUiBridge) != 0u;
    flags.enable_movies = (bits & kExtraFlagMovies) != 0u;
    flags.enable_audio_cues = (bits & kExtraFlagAudioCues) != 0u;
    theme = (bits & kExtraFlagUiThemeModern) != 0u ? UiThemeMode::Modern : UiThemeMode::Classic;
}

void AppendBytes(std::vector<byte>& out, const void* data, usize size) {
    if (size == 0u) return;
    const usize offset = out.size();
    out.resize(offset + size);
    std::memcpy(out.data() + offset, data, size);
}

[[nodiscard]] bool ReadBytes(ByteSpan src, usize& offset, void* dst, usize size) noexcept {
    if (offset > src.size() || size > src.size() - offset) return false;
    if (size > 0u) std::memcpy(dst, src.data() + offset, size);
    offset += size;
    return true;
}

void AppendString(std::vector<byte>& out, const Str& text) {
    const u32 len = static_cast<u32>(text.size());
    AppendBytes(out, &len, sizeof(len));
    AppendBytes(out, text.data(), len);
}

[[nodiscard]] bool ReadString(ByteSpan src, usize& offset, Str& text) {
    u32 len = 0u;
    if (!ReadBytes(src, offset, &len, sizeof(len)) || len > src.size() - offset) return false;
    text.assign(reinterpret_cast<const char*>(src.data() + offset), len);
    offset += len;
    return true;
}

} // namespace

const FieldMap* Runtime::CurrentArea(const GameContent& content) const noexcept {
    return AreaTransitionController::ResolveArea(content, m_area_index);
}

void Runtime::EnterNewGame(const GameContent& content) {
    InitializeDefaultSession(m_world.Registry(), m_session, m_hero_name, content);
    m_field.Reset();
    m_battle.Reset();
    m_menus.Reset();
    ApplyFeatureFlags();
    m_movie.Reset();

    const AreaLoadRequest req{
        .area_id = Str(kDefaultStartAreaId),
        .spawn_pos = kNewGameStartPos,
        .scene_id = kNewGameSceneId,
        .scene_step = 0u,
        .facing = 0u,
        .loading_ticks = 0u,
        .fade_in_frames = kNewGameFadeInFrames,
    };
    AreaLoadContext lctx{m_world,  content, m_session,    m_features, m_story,
                         m_camera, m_fade,  m_area_index, m_scene_id, m_scene_step};
    m_area_loader.ExecuteLoadNow(req, lctx);
    m_mode = GameMode::Field;
    if (m_features.enable_movies) {
        RequestMovie(MovieRequest::Unmounted(kNewGameMovieId), GameMode::Field);
    }
    SyncUiBridgeForMode(content, true);
}

void Runtime::Start(bool is_reload) {
    const GameContent& content = GetGameContent(m_host);
    InitializeDefaultSession(m_world.Registry(), m_session, m_hero_name, content);
    m_camera.RebuildBasis();
    if (!is_reload || m_host.reload_state.size() < sizeof(ReloadHeader)) {
        m_mode = GameMode::Title;
        m_title.Reset();
        m_start_screen.Reset();
        m_name_entry.Reset(m_hero_name);
        m_config_window.Reset();
        m_movie.Reset();
        ApplyFeatureFlags();
        if (m_features.enable_movies) {
            RequestMovie(MovieRequest::Unmounted(kIntroMovieId), GameMode::Title);
        }
        SyncUiBridgeForMode(content, false);
        Render();
        return;
    }

    ReloadHeader hdr{};
    std::memcpy(&hdr, m_host.reload_state.data(), sizeof(ReloadHeader));
    if (hdr.magic != kReloadMagic || hdr.version != kReloadVersion) {
        m_mode = GameMode::Title;
        m_title.Reset();
        m_movie.Reset();
        ApplyFeatureFlags();
        SyncUiBridgeForMode(content, false);
        Render();
        return;
    }

    m_mode = IsValidGameMode(hdr.mode) ? static_cast<GameMode>(hdr.mode) : GameMode::Title;
    m_options.message_speed = hdr.message_speed % kMessageSpeedCount;
    m_options.window_style = hdr.window_style % kWindowStyleCount;
    m_options.window_clut = hdr.window_clut % kWindowClutCount;
    m_options.mono_sound = hdr.mono_sound != 0u;
    m_options.autorun = hdr.autorun != 0u;
    m_options.controller_preset = hdr.controller_preset & 1u;
    UnpackFeatureBits(hdr.feature_bits, m_features, m_session.pending_config_return_camp);
    UiThemeMode ui_theme = UiThemeMode::Classic;
    UnpackExtraFeatureBits(hdr.extra_feature_bits, m_features, ui_theme);
    m_movie.Reset();
    ApplyFeatureFlags();
    m_menus.UiBridge().SetTheme(ui_theme);
    m_features.recovery_mode = static_cast<systems::RecoveryMode>(
        std::min<u8>(hdr.recovery_mode, static_cast<u8>(systems::RecoveryMode::Full)));
    m_session.leader_form =
        static_cast<CharacterForm>(std::min<u8>(hdr.leader_form, static_cast<u8>(CharacterForm::None)));
    m_area_index = hdr.area_index;
    m_scene_id = hdr.scene_id;
    m_scene_step = hdr.scene_step;
    m_session.encounters_won = hdr.encounters_won;
    m_session.inventory.currency = hdr.currency;
    m_story.scene = m_scene_id;
    m_story.step = m_scene_step;
    m_tick_count = hdr.tick_count;
    m_reload_count = hdr.reload_count + 1u;
    m_sim_seconds = hdr.sim_seconds;
    m_camera.target = {hdr.cam_tx, hdr.cam_ty, hdr.cam_tz};
    m_camera.angles_rad.z = hdr.cam_yaw;
    m_camera.RebuildBasis();

    usize offset = sizeof(ReloadHeader);
    const ByteSpan src(m_host.reload_state.data(), m_host.reload_state.size());
    if (hdr.name_len > 0u && hdr.name_len <= src.size() - offset) {
        m_hero_name.assign(reinterpret_cast<const char*>(src.data() + offset), hdr.name_len);
        offset += hdr.name_len;
    }
    m_session.save_slots.resize(std::max<usize>(kDefaultSaveSlotCount, hdr.save_slot_count));
    for (u32 i = 0u; i < hdr.save_slot_count; ++i) {
        SaveSlotRecord& slot = m_session.save_slots[i];
        u8 occ = 0u;
        u32 env_len = 0u;
        if (!ReadBytes(src, offset, &occ, sizeof(occ)) || !ReadString(src, offset, slot.label) ||
            !ReadString(src, offset, slot.area_id) || !ReadBytes(src, offset, &env_len, sizeof(env_len)) ||
            env_len > src.size() - offset) {
            break;
        }
        slot.occupied = occ != 0u;
        slot.envelope_bytes.resize(env_len);
        (void)ReadBytes(src, offset, slot.envelope_bytes.data(), env_len);
    }
    SyncUiBridgeForMode(content, true);
    Render();
}

void Runtime::Suspend() {
    ReloadHeader hdr{};
    hdr.mode = static_cast<u8>(m_mode);
    hdr.message_speed = m_options.message_speed;
    hdr.window_style = m_options.window_style;
    hdr.window_clut = m_options.window_clut;
    hdr.mono_sound = m_options.mono_sound ? 1u : 0u;
    hdr.autorun = m_options.autorun ? 1u : 0u;
    hdr.controller_preset = m_options.controller_preset;
    hdr.feature_bits = PackFeatureBits(m_features, m_session.pending_config_return_camp);
    hdr.extra_feature_bits = PackExtraFeatureBits(m_features, m_menus.UiBridge().Theme());
    hdr.recovery_mode = static_cast<u8>(m_features.recovery_mode);
    hdr.leader_form = static_cast<u8>(m_session.leader_form);
    hdr.area_index = m_area_index;
    hdr.scene_id = m_scene_id;
    hdr.scene_step = m_scene_step;
    hdr.encounters_won = m_session.encounters_won;
    hdr.currency = m_session.inventory.currency;
    hdr.tick_count = m_tick_count;
    hdr.reload_count = m_reload_count;
    hdr.sim_seconds = m_sim_seconds;
    hdr.cam_tx = m_camera.target.x;
    hdr.cam_ty = m_camera.target.y;
    hdr.cam_tz = m_camera.target.z;
    hdr.cam_yaw = m_camera.angles_rad.z;
    hdr.name_len = static_cast<u32>(m_hero_name.size());
    hdr.save_slot_count = static_cast<u32>(m_session.save_slots.size());

    auto& out = m_host.reload_state;
    out.clear();
    AppendBytes(out, &hdr, sizeof(ReloadHeader));
    AppendBytes(out, m_hero_name.data(), m_hero_name.size());
    for (const SaveSlotRecord& slot : m_session.save_slots) {
        const u8 occ = slot.occupied ? 1u : 0u;
        const u32 env_len = static_cast<u32>(slot.envelope_bytes.size());
        AppendBytes(out, &occ, sizeof(occ));
        AppendString(out, slot.label);
        AppendString(out, slot.area_id);
        AppendBytes(out, &env_len, sizeof(env_len));
        AppendBytes(out, slot.envelope_bytes.data(), env_len);
    }
}

} // namespace bof3
