#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/precision.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <engine/core/hash.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <sdk/game_api.hpp>

namespace bof3::scene {
namespace {

// The host encodes visible documents and their input events with the same screen bits.
constexpr u32 kFieldHud = 1u << 0u;
constexpr u32 kBattleHud = 1u << 1u;
constexpr u32 kCampMenu = 1u << 2u;
constexpr u32 kDialogue = 1u << 3u;
constexpr u32 kShopMenu = 1u << 4u;
constexpr u32 kTitleScreen = 1u << 5u;
constexpr u32 kSettingsScreen = 1u << 6u;
constexpr u32 kWorldMap = 1u << 7u;
constexpr u32 kFishingHud = 1u << 8u;
constexpr u32 kFairyVillage = 1u << 9u;
constexpr u32 kSaveBrowser = 1u << 10u;

constexpr u32 kOpeningDaunaScene = 5u;
constexpr f64 kDefaultEngineDt = 1.0 / 60.0;
constexpr usize kInitialScenarioActions = 16u;
constexpr usize kInitialScenarioFlags = 64u;
constexpr usize kInitialActorScriptEvents = 16u;

constexpr std::array<const char*, 11> kSceneKindNames{
    "Title", "Field", "Battle", "Camp", "Menu", "Inn", "Shop", "WorldMap", "Fishing", "FairyVillage", "Custom",
};

[[nodiscard]] const char* TitleStageName(ui::title::TitleStage stage) noexcept {
    switch (stage) {
    case ui::title::TitleStage::LogoFmv:
        return "Logo";
    case ui::title::TitleStage::OpeningFmv:
        return "OpeningMovie";
    case ui::title::TitleStage::TitleScreen:
        return "Title";
    case ui::title::TitleStage::StartMenu:
    case ui::title::TitleStage::LoadBrowser:
        return "StartMenu";
    case ui::title::TitleStage::NameEntry:
        return "NameEntry";
    case ui::title::TitleStage::Config:
        return "Config";
    }
    return "Title";
}

[[nodiscard]] bool IsTitleMovieOrFade(const ui::title::TitleOverlay& ov) noexcept {
    if (ov.Stage() == ui::title::TitleStage::LogoFmv || ov.Stage() == ui::title::TitleStage::OpeningFmv) return true;
    return ov.Stage() == ui::title::TitleStage::TitleScreen && ov.AnimPhase() == ui::title::TitleAnimPhase::FadeOut;
}

} // namespace

void EmitMenuNavigationSfx(SceneHost& host, u32 repeated, u32 pressed) noexcept {
    if ((pressed & sdk::kInputConfirm) != 0u) {
        host.PlaySfxCue(sfx::kConfirm);
    } else if ((pressed & sdk::kInputCancel) != 0u) {
        host.PlaySfxCue(sfx::kCancel);
    } else if ((repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
        host.PlaySfxCue(sfx::kCursor);
    }
}

SceneHost::SceneHost()
    : m_story_audio(::core::memory::MakeHeapBox<SceneStoryAudioSubHost>()),
      m_render_subhost(::core::memory::MakeHeapBox<SceneRenderSubHost>()) {
    m_render_subhost->scratch.PreReserve();
    m_story_audio->scenario_host.actions.reserve(kInitialScenarioActions);
    m_story_audio->scenario_host.flags.reserve(kInitialScenarioFlags);
    m_story_audio->actor_script_host.events.reserve(kInitialActorScriptEvents);
    for (auto& card : m_memcards) card = save::MakeBlankMemoryCard();
    // Resolve the live VM at dispatch time so a reload never leaves callbacks bound to the retired VM.
    using Field = std::pair<StrView, sim::LuauScalar>;
    m_script_events.Add(Bus().Subscribe<SpellCast>([this](const SpellCast& event) {
        if (auto& vm = m_story_audio->luau_host) {
            const std::array fields{Field{"spell_id", static_cast<f64>(event.spell_id)},
                                    Field{"caster_index", static_cast<f64>(event.caster.index)},
                                    Field{"caster_generation", static_cast<f64>(event.caster.generation)}};
            vm->DispatchEvent(::core::StrID{"spell_cast"}, fields);
            (void)vm->InvokeGameHook("spell_cast", event.spell_id);
        }
    }));
    m_script_events.Add(Bus().Subscribe<BossPhaseChanged>([this](const BossPhaseChanged& event) {
        if (auto& vm = m_story_audio->luau_host) {
            const std::array fields{Field{"previous", static_cast<f64>(event.previous)},
                                    Field{"current", static_cast<f64>(event.current)},
                                    Field{"boss_index", static_cast<f64>(event.boss.index)},
                                    Field{"boss_generation", static_cast<f64>(event.boss.generation)}};
            vm->DispatchEvent(::core::StrID{"boss_phase_changed"}, fields);
            (void)vm->InvokeGameHook("boss_phase_changed", event.current);
        }
    }));
    m_script_events.Add(Bus().Subscribe<AreaLoaded>([this](const AreaLoaded& event) {
        if (auto& vm = m_story_audio->luau_host) {
            const std::array fields{Field{"area_index", static_cast<f64>(event.area_index)},
                                    Field{"area_id", event.area_id}};
            vm->DispatchEvent(::core::StrID{"area_loaded"}, fields);
            (void)vm->InvokeGameHook("area_loaded", event.area_index, event.area_id);
        }
    }));
    RegisterBuiltinScenes(m_scene_factory);
    HydrateDefaultSpuBank();
    RegisterAllOverlays();
    HydrateCatalogSubsystems();
    EnsureDefaultParty();
    EnterTitle(nullptr);
}

SceneHost::~SceneHost() {
    Unload(m_services, false);
    m_scene_stack.Clear(*this);
}

const story::ProgramRegistry<story::ScenarioProgram>& SceneHost::Scenarios() const noexcept {
    return m_story_audio->scenarios;
}
story::ProgramRegistry<story::ScenarioProgram>& SceneHost::Scenarios() noexcept {
    return m_story_audio->scenarios;
}
const story::ProgramRegistry<story::AreaProgram>& SceneHost::Areas() const noexcept {
    return m_story_audio->areas;
}
story::ProgramRegistry<story::AreaProgram>& SceneHost::Areas() noexcept {
    return m_story_audio->areas;
}
const story::ProgramRegistry<story::spells::SpellProgram>& SceneHost::Spells() const noexcept {
    return m_story_audio->bmagic;
}
story::ProgramRegistry<story::spells::SpellProgram>& SceneHost::Spells() noexcept {
    return m_story_audio->bmagic;
}
const story::ProgramRegistry<story::boss::BossEncounter>& SceneHost::Bosses() const noexcept {
    return m_story_audio->bosses;
}
story::ProgramRegistry<story::boss::BossEncounter>& SceneHost::Bosses() noexcept {
    return m_story_audio->bosses;
}
const story::ProgramRegistry<story::FieldPartyPreset>& SceneHost::PartyPresets() const noexcept {
    return m_story_audio->plchars;
}
story::ProgramRegistry<story::FieldPartyPreset>& SceneHost::PartyPresets() noexcept {
    return m_story_audio->plchars;
}
const story::ScenarioHost& SceneHost::ScenarioHost() const noexcept {
    return m_story_audio->scenario_host;
}
const bof3::party::DragonCatalog& SceneHost::Dragons() const noexcept {
    return m_story_audio->dragons;
}
const bof3::party::MasterRoster& SceneHost::Masters() const noexcept {
    return m_story_audio->masters;
}
const bof3::core::StableIdRegistry& SceneHost::StableIds() const noexcept {
    return m_story_audio->stable_ids;
}
const sim::PrototypeDb& SceneHost::LivePrototypes() const noexcept {
    return m_story_audio->live_catalog;
}
audio::SPUSynth* SceneHost::SpuSynth() noexcept {
    return &m_story_audio->spu_synth;
}
const story::PsxPrimEmitter& SceneHost::RenderEmitter() const noexcept {
    return m_render_subhost->scratch.emitter;
}

bool SceneHost::PushScene(std::unique_ptr<IScene> scene) {
    return m_scene_stack.Push(*this, std::move(scene));
}
bool SceneHost::PushScene(StrView scene_id) {
    auto created = m_scene_factory.Create(scene_id);
    return created ? PushScene(std::move(created)) : false;
}
bool SceneHost::PopScene() {
    return m_scene_stack.Pop(*this);
}
bool SceneHost::ReplaceScene(std::unique_ptr<IScene> scene) {
    return m_scene_stack.ReplaceTop(*this, std::move(scene));
}
bool SceneHost::ReplaceScene(StrView scene_id) {
    auto created = m_scene_factory.Create(scene_id);
    return created ? ReplaceScene(std::move(created)) : false;
}
bool SceneHost::ResetSceneStack(std::unique_ptr<IScene> root_scene) {
    return m_scene_stack.ReplaceAll(*this, std::move(root_scene));
}
StrView SceneHost::ActiveSceneId() const noexcept {
    const IScene* top = m_scene_stack.Top();
    return top != nullptr ? top->SceneId() : StrView{};
}

bool SceneHost::Load(const sdk::HostServiceTable* services, bool is_reload) {
    m_services = services;
    if (m_achievements.TotalCount() == 0u) extras::RegisterBof3Achievements(m_achievements);
    constexpr usize kInitialUnlockedScratch = 16u;
    m_unlocked_scratch.reserve(kInitialUnlockedScratch);
    AttachContentFromServices(services);
    EnsureDefaultParty();
    InitializeModdingAndAudio(services);
    m_render_subhost->scratch.ReleaseRetainedMeshes(services);
    m_render_subhost->scratch.ClearTextureCache();
    m_render_subhost->ui_presenter.Unload(services);
    if (m_content != nullptr && sdk::SupportsRender(services)) {
        (void)m_render_subhost->ui_presenter.Upload(services, *m_content);
    }
    if (is_reload) {
        ++m_reload_count;
    } else {
        EnterTitle(nullptr);
    }
    EmitFrameHud(services);
    return true;
}

void SceneHost::Quiesce(const sdk::HostServiceTable* services, bool /*is_reload*/) noexcept {
    CloseVideoStream(services);
}

void SceneHost::Unload(const sdk::HostServiceTable* services, bool /*is_reload*/) noexcept {
    if (m_story_audio->luau_host) {
        (void)m_story_audio->luau_host->TryPersistModSaves();
    }
    CloseVideoStream(services);
    m_render_subhost->ui_presenter.Unload(services);
    m_spu_attached = false;
    m_services = nullptr;
    m_render_subhost->scratch.ReleaseRetainedMeshes(services);
    m_render_subhost->scratch.ClearTextureCache();
}

SceneKind SceneHost::ActiveSceneKind() const noexcept {
    if (const IScene* top = m_scene_stack.Top(); top != nullptr) {
        if (const auto kind = top->BuiltinKind(); kind.has_value()) return *kind;
        return SceneKind::Custom;
    }
    const usize idx = m_scene.index();
    return idx <= static_cast<usize>(SceneKind::Custom) ? static_cast<SceneKind>(idx) : SceneKind::Title;
}

const char* SceneHost::ActiveModeName() const noexcept {
    if (const IScene* top = m_scene_stack.Top(); top != nullptr && !top->BuiltinKind().has_value()) {
        return top->ModeName(*this);
    }
    if (const auto* title = std::get_if<TitleScene>(&m_scene)) return TitleStageName(title->overlay.Stage());
    if (const auto* field = std::get_if<FieldScene>(&m_scene))
        return field->dialogue_box.Active() ? "Dialogue" : "Field";
    const auto idx = static_cast<usize>(ActiveSceneKind());
    return idx < kSceneKindNames.size() ? kSceneKindNames[idx] : "Title";
}

void SceneHost::SetPrecisionPolicy(bof3::core::PrecisionPolicy policy) noexcept {
    m_precision = policy;
    if (auto* field = std::get_if<FieldScene>(&m_scene)) field->controller.SetPrecisionPolicy(policy);
}

bool SceneHost::SetPrecisionFromName(StrView name) noexcept {
    const auto parsed = bof3::core::ParseQuantizationMode(name);
    if (!parsed.has_value()) return false;
    SetPrecisionMode(*parsed);
    return true;
}

void SceneHost::StepTitleScene(TitleScene& title, const SceneTickInput& input) {
    StepTitleSceneTick(title, input.repeated, input.pressed);
}

void SceneHost::StepFieldScene(FieldScene& field, const SceneTickInput& input) {
    StepFieldTick(field, input.held, input.pressed, input.repeated, input.move_x, input.move_y, input.look_x,
                  input.look_y, input.fixed_dt);
}

void SceneHost::StepBattleScene(BattleScene& battle, const SceneTickInput& input) {
    // Preserve an existing combat modifier when scripts are reloaded during battle.
    if (m_story_audio->luau_host && !battle.resolver.Formulas().normal_damage_modifier.Active()) {
        auto formulas = battle.resolver.Formulas();
        formulas.normal_damage_modifier.context.owner = &m_runtime.Rules();
        formulas.normal_damage_modifier.callbacks.final_damage = [](CombatDamageModifier::Context context,
                                                                    i32 damage) noexcept {
            const auto* registry = static_cast<const sim::RulePipelineRegistry*>(context.owner);
            const auto result =
                bof3::core::EvaluateLuauRule(registry, ::core::StrID{"battle.damage"}, damage, "normal");
            f64 value = result.cancelled ? static_cast<f64>(damage) : result.value;
            const auto capped = bof3::core::EvaluateLuauRule(registry, ::core::StrID{"bof3.damage_limit"}, value);
            if (!capped.cancelled) value = capped.value;
            return static_cast<i32>(
                std::clamp<f64>(value, std::numeric_limits<i32>::min(), std::numeric_limits<i32>::max()));
        };
        battle.resolver.SetFormulas(formulas);
    }
    StepBattleTick(battle, input.pressed, input.repeated, input.fixed_dt);
}

void SceneHost::StepTitleSceneTick(TitleScene& title, u32 repeated, u32 pressed) {
    EmitMenuNavigationSfx(*this, repeated, pressed);
    const bool prev_mono = m_mono_sound;
    const auto out = title.overlay.Tick(repeated, pressed, m_hero_name, title.config);
    m_window_style = title.config.window_style;
    m_window_clut = title.config.window_clut;
    m_message_speed = title.config.message_speed;
    m_autorun = title.config.autorun;
    m_mono_sound = title.config.mono_sound;
    m_controller_preset = title.config.controller_preset;
    if (m_mono_sound != prev_mono) SyncAudioMix();
    m_game_clock.SetMode(IsTitleMovieOrFade(title.overlay) ? bof3::core::TickMode::MovieOrFade60Hz
                                                           : bof3::core::TickMode::Gameplay30Hz);
    if (out.result == ui::title::TitleFlowResult::EnterNewGame) {
        m_scene_number = kOpeningDaunaScene;
        m_scene_step = 0u;
        m_story.scene = m_scene_number;
        m_story.step = m_scene_step;
        m_active_scenario_id = story::Id(story::Chapter::DaunaMine);
        m_scenario_state = {};
        m_scenario_state.scenario_id = static_cast<u8>(m_active_scenario_id);
        m_scenario_state.step = 0u;
        EnterField(kDaunaMineAreaId, "area024");
    } else if (out.result == ui::title::TitleFlowResult::LoadSaveSlot) {
        const usize port_idx = out.load_port == save::MemoryCardPort::Port2 ? 1u : 0u;
        const auto card_bytes = title.overlay.MemoryCards().CardBytes(out.load_port);
        if (card_bytes.size() == save::kPs1MemCardSize) {
            m_memcards[port_idx].assign(card_bytes.begin(), card_bytes.end());
        }
        if (!LoadFromSlot(out.load_slot, out.load_port)) {
            EnterField(m_return_location.valid ? m_return_location.area_id : kDaunaMineAreaId,
                       m_return_location.valid ? StrView{m_return_location.area_slug} : StrView{"area024"},
                       m_return_location.valid ? Opt<Vec3>{m_return_location.position} : Opt<Vec3>{});
        }
    }
}

void SceneHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    ++m_tick_count;
    m_play_seconds += fixed_dt;
    m_toast.Tick();
    if (m_achievements.HasPendingUnlocks()) {
        m_unlocked_scratch.clear();
        m_achievements.DrainNewlyUnlocked(m_unlocked_scratch);
        if (!m_unlocked_scratch.empty()) {
            if (const auto* def = m_achievements.FindDef(m_unlocked_scratch.front())) {
                std::array<char, extras::HudToastState::kCapacity> buf{};
                const auto res =
                    std::format_to_n(buf.data(), static_cast<isize>(buf.size() - 1u), "Unlocked: {}", def->title);
                ShowToast(StrView{buf.data(), static_cast<usize>(res.out - buf.data())});
            }
        }
    }
    if ((pressed & sdk::kInputSave) != 0u) {
        (void)QuickSave();
    } else if ((pressed & sdk::kInputLoad) != 0u) {
        (void)QuickLoad();
    }
    if (m_game_clock.Mode() == bof3::core::TickMode::Gameplay30Hz) {
        m_play_clock.play_clock = bof3::core::PlayClock::Advance(m_play_clock.play_clock);
    }
    if (m_ending_credits_active &&
        (m_scene_stack.Top() == nullptr || StrView{m_scene_stack.Top()->ModeName(*this)} != "EndingCredits")) {
        ++m_ending_credits_ticks;
        if ((pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
            m_ending_credits_active = false;
            EnterTitle(nullptr);
        }
        return;
    }
    if (m_fade.active) {
        StepFadeTick(fixed_dt);
        return;
    }

    if (m_story_audio->luau_host) {
        m_story_audio->luau_host->SetCurrentTick(m_tick_count);
    }
    const SceneTickInput in{held, pressed, repeated, move_x, move_y, look_x, look_y, fixed_dt};
    m_scene_stack.Tick(*this, in);
}

void SceneHost::SyncReplacementUi(u32 mask) {
    const auto ui = sdk::HostServices{m_services}.UI();
    const auto* field = std::get_if<FieldScene>(&m_scene);
    const auto* battle = std::get_if<BattleScene>(&m_scene);
    const auto* camp = std::get_if<CampSceneState>(&m_scene);
    const auto sync_visibility = [&](u32 bit, const char* screen_id, bool active) {
        if (!active && (mask & bit) != 0u) {
            if (ui.HideScreen(screen_id)) m_auto_hidden_ui_screens |= bit;
        } else if (active && (m_auto_hidden_ui_screens & bit) != 0u) {
            if (ui.ShowScreen(screen_id)) m_auto_hidden_ui_screens &= ~bit;
        }
    };
    const bool camp_dialogue_active = camp != nullptr && !camp->scene.ActiveDialogue().empty();
    const bool dialogue_active = (field != nullptr && field->dialogue_box.Active()) || camp_dialogue_active;
    sync_visibility(kFieldHud, "field_hud", field != nullptr);
    sync_visibility(kBattleHud, "battle_hud", battle != nullptr);
    sync_visibility(kCampMenu, "camp_menu", std::holds_alternative<MenuScene>(m_scene));
    sync_visibility(kDialogue, "dialogue_overlay", dialogue_active);
    sync_visibility(kShopMenu, "shop_menu", std::holds_alternative<ShopScene>(m_scene));
    const auto* title = std::get_if<TitleScene>(&m_scene);
    const bool title_root_active = title != nullptr && (title->overlay.Stage() == ui::title::TitleStage::TitleScreen ||
                                                        title->overlay.Stage() == ui::title::TitleStage::StartMenu);
    const bool settings_active = title != nullptr && title->overlay.Stage() == ui::title::TitleStage::Config;
    const bool save_browser_active = title != nullptr && title->overlay.Stage() == ui::title::TitleStage::LoadBrowser;
    sync_visibility(kTitleScreen, "title_screen", title_root_active);
    sync_visibility(kSettingsScreen, "settings_and_mods", settings_active);
    sync_visibility(kWorldMap, "world_map", std::holds_alternative<WorldMapScene>(m_scene));
    sync_visibility(kFishingHud, "fishing_hud", std::holds_alternative<FishingScene>(m_scene));
    sync_visibility(kFairyVillage, "fairy_village", std::holds_alternative<FairyVillageScene>(m_scene));
    sync_visibility(kSaveBrowser, "save_browser", save_browser_active);
    const auto text = [&](const char* key, const Str& value) {
        sdk::UIValue binding{};
        binding.kind = sdk::kUIText;
        binding.text = value.c_str();
        (void)ui.SetValue(key, binding);
    };
    const auto number = [&](const char* key, i64 value) {
        sdk::UIValue binding{};
        binding.kind = sdk::kUIInt;
        binding.integer = value;
        (void)ui.SetValue(key, binding);
    };
    text("theme.id", m_ui_theme_id);
    if (field != nullptr) {
        if ((mask & kFieldHud) != 0u && m_current_area != nullptr) {
            text("field.area_name", m_current_area->display_name);
            number("field.currency", m_inventory.currency);
        }
        if ((mask & kDialogue) != 0u && field->dialogue_box.Active()) {
            text("dialogue.speaker", field->dialogue_box.Speaker());
            text("dialogue.body", field->dialogue_box.VisiblePageText());
        }
    } else if (camp_dialogue_active && (mask & kDialogue) != 0u) {
        text("dialogue.body", camp->scene.ActiveDialogue());
    } else if (battle != nullptr && (mask & kBattleHud) != 0u) {
        number("battle.boss.phase", battle->boss_ctx.phase_tier);
    }
}

void SceneHost::Tick(const sdk::HostServiceTable* services, f64 engine_dt) {
    m_services = services;
    u32 held = 0u;
    u32 pressed = 0u;
    u32 repeated = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    if (services != nullptr && services->read_input != nullptr) {
        sdk::GameInput in{};
        if (services->read_input(services->host, &in)) {
            held = in.held_mask;
            pressed = in.pressed_mask;
            repeated = in.repeated_mask;
            move_x = in.move_x;
            move_y = in.move_y;
            look_x = in.look_x;
            look_y = in.look_y;
            if (in.width > 0u) m_viewport_w = in.width;
            if (in.height > 0u) m_viewport_h = in.height;
            constexpr u8 kMaxGlyphFamily = static_cast<u8>(sim::InputGlyphFamily::Nintendo);
            if (in.input_glyph_family <= kMaxGlyphFamily) {
                m_render_subhost->ui_presenter.SetGlyphFamily(
                    static_cast<sim::InputGlyphFamily>(in.input_glyph_family));
            }
        }
    }
    const u32 replaced = sdk::GetReplacedUiScreensMask(services);
    sdk::UiActionEvent action{};
    while (sdk::PollUiAction(services, action)) {
        if (action.action_type != 0u || (replaced & action.screen_id) == 0u || m_fade.active) continue;
        if (action.screen_id == kSettingsScreen) {
            if (action.element_hash == ::core::Fnv1a64Str("settings-theme-classic")) {
                m_ui_theme_id = "bof3.classic";
                continue;
            }
            if (action.element_hash == ::core::Fnv1a64Str("settings-theme-modern")) {
                m_ui_theme_id = "bof3.modern";
                continue;
            }
        }
        const auto* field = std::get_if<FieldScene>(&m_scene);
        if (!field) continue;
        if (field->dialogue_box.Active() && action.screen_id == kDialogue &&
            action.element_hash == ::core::Fnv1a64Str("dialogue-next")) {
            pressed |= sdk::kInputConfirm;
        } else if (!field->dialogue_box.Active() && action.screen_id == kFieldHud &&
                   action.element_hash == ::core::Fnv1a64Str("field-open-camp")) {
            pressed |= sdk::kInputMenu;
        }
    }
    const f64 clamped_dt = (engine_dt > 0.0 && std::isfinite(engine_dt)) ? engine_dt : kDefaultEngineDt;
    pressed |= (held & ~m_prev_buttons);
    if (repeated == 0u) repeated = m_repeater.Step(held, pressed, clamped_dt);
    m_prev_buttons = held;

    m_latched_pressed |= pressed;
    m_latched_repeated |= repeated;

    const auto batch = m_game_clock.Accumulate(clamped_dt);
    m_runtime.BeginFrame(clamped_dt, false);

    const u32 latched_pressed = m_latched_pressed;
    const u32 latched_repeated = m_latched_repeated;
    if (batch.steps != 0u) {
        m_latched_pressed = 0u;
        m_latched_repeated = 0u;
    }

    for (u32 step = 0u; step < batch.steps; ++step) {
        const u32 step_pressed = (step == 0u) ? latched_pressed : 0u;
        const u32 step_repeated = (step == 0u) ? latched_repeated : 0u;
        const auto previous_area = m_current_area_index;
        const auto previous_kind = ActiveSceneKind();
        StepSingleTick(held, step_pressed, step_repeated, move_x, move_y, look_x, look_y, batch.fixed_dt);
        if (ActiveSceneKind() == SceneKind::Field &&
            (previous_kind != SceneKind::Field || previous_area != m_current_area_index) && m_current_area != nullptr) {
            Bus().Emit<AreaLoaded>(AreaLoaded{m_current_area_index, Str{m_current_area->area_id}});
        }
        m_runtime.Tick(batch.fixed_dt);
    }
    if ((replaced | m_auto_hidden_ui_screens) != 0u) SyncReplacementUi(replaced);
    m_runtime.EndFrame();
}

u32 SceneHost::ActivePartyPresetId() const noexcept {
    constexpr u32 kAdultScenarioThreshold = 8u;
    const bool adult_era = m_active_scenario_id >= kAdultScenarioThreshold;
    std::array<CharacterForm, story::kPartyGroupSlots> forms{CharacterForm::None, CharacterForm::None,
                                                             CharacterForm::None};
    constexpr usize kSlotTeepo = 3u;
    constexpr usize kSlotMomo = 4u;
    constexpr usize kSlotPeco = 5u;
    constexpr usize kSlotGarr = 6u;
    for (usize i = 0u; i < m_roster.active_members.size() && i < story::kPartyGroupSlots; ++i) {
        const CharacterId m = m_roster.active_members[i];
        if (!m_roster.Contains(m)) continue;
        switch (ResolvePartySpriteSlot(m_roster, m)) {
        case 0u:
            forms[i] = adult_era ? CharacterForm::RyuAdult : CharacterForm::RyuChild;
            break;
        case 1u:
            forms[i] = adult_era ? CharacterForm::NinaAdult : CharacterForm::NinaChild;
            break;
        case 2u:
            forms[i] = CharacterForm::Rei;
            break;
        case kSlotTeepo:
            forms[i] = CharacterForm::Teepo;
            break;
        case kSlotMomo:
            forms[i] = CharacterForm::Momo;
            break;
        case kSlotPeco:
            forms[i] = CharacterForm::Peco;
            break;
        case kSlotGarr:
            forms[i] = CharacterForm::Garr;
            break;
        default:
            forms[i] = CharacterForm::RyuChild;
            break;
        }
    }
    return story::FindFieldPartyPresetId(m_story_audio->plchars, forms).value_or(0u);
}

u8 SceneHost::DispatchAreaScript(u8 script_index) {
    const auto* field = std::get_if<FieldScene>(&m_scene);
    if (field == nullptr) return 0u;
    const auto* area_prog = m_story_audio->areas.Find(field->area_id);
    if (area_prog == nullptr) return 0u;
    story::AreaScriptContext actx{};
    actx.area_id = field->area_id;
    const Vec3 pos = field->controller.Leader().position;
    actx.player_cell_x = static_cast<i32>(std::floor(pos.x));
    actx.player_cell_y = static_cast<i32>(std::floor(pos.z));
    actx.frame_count = static_cast<u32>(m_tick_count);
    actx.prim_emitter = &m_render_subhost->scratch.emitter;
    return area_prog->RunScript(actx, script_index);
}

} // namespace bof3::scene
