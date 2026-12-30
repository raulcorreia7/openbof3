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

[[nodiscard]] i64 SafePercent(i64 value, i64 maximum) noexcept {
    if (maximum <= 0) return 0;
    const i64 clamped = std::clamp<i64>(value, 0, maximum);
    return std::clamp<i64>((clamped * 100) / maximum, 0, 100);
}

[[nodiscard]] Str MakePortraitTag(StrView name) {
    Str tag;
    tag.reserve(3u);
    for (const char ch : name) {
        const bool is_digit = ch >= '0' && ch <= '9';
        const bool is_upper = ch >= 'A' && ch <= 'Z';
        const bool is_lower = ch >= 'a' && ch <= 'z';
        if (is_digit || is_upper || is_lower) {
            tag.push_back(is_lower ? static_cast<char>(ch - 'a' + 'A') : ch);
            if (tag.size() == 3u) break;
        }
    }
    return tag.empty() ? Str{"CHR"} : tag;
}

[[nodiscard]] Str FormatPlayClock(f64 total_seconds) {
    const i64 secs = std::max<i64>(0, static_cast<i64>(std::floor(total_seconds)));
    const i64 hours = secs / 3600;
    const i64 mins = (secs / 60) % 60;
    const i64 rem = secs % 60;
    return std::format("{:02}:{:02}:{:02}", hours, mins, rem);
}

[[nodiscard]] const char* FishingPhaseLabel(field::FishingPhase phase) noexcept {
    switch (phase) {
    case field::FishingPhase::SpotSelect:
        return "Spot Select";
    case field::FishingPhase::TackleSelect:
        return "Tackle Select";
    case field::FishingPhase::CastRadar:
        return "Ready to Cast";
    case field::FishingPhase::UnderwaterWait:
        return "Waiting for Bite";
    case field::FishingPhase::HookedReel:
        return "Hooked! Reel In";
    case field::FishingPhase::CatchCard:
        return "Catch Recorded";
    case field::FishingPhase::ManilloShop:
        return "Manillo Shop";
    }
    return "Fishing";
}

[[nodiscard]] const char* WorldVehicleLabel(world::WorldVehicle vehicle) noexcept {
    switch (vehicle) {
    case world::WorldVehicle::Walk:
        return "On Foot";
    case world::WorldVehicle::Ship:
        return "Ship";
    case world::WorldVehicle::BlackShip:
        return "Black Ship";
    case world::WorldVehicle::Air:
        return "Airship";
    }
    return "On Foot";
}

[[nodiscard]] Str ResolveStackDisplayName(const GameContent* content, ::core::StrID stack_id) {
    if (const auto* item = menu::CampMenu::FindItemByStackId(content, stack_id);
        item != nullptr && !item->name.empty()) {
        return item->name;
    }
    const StrView resolved = ::core::GlobalInterner().Resolve(stack_id);
    return resolved.empty() ? Str{"Item"} : Str{resolved};
}

[[nodiscard]] Str ResolveItemDisplayName(const GameContent* content, u32 category, u32 item_id) {
    if (content != nullptr) {
        for (const auto& item : content->items) {
            if (item.category == category && item.id == item_id && !item.name.empty()) return item.name;
        }
        for (const auto& item : content->items) {
            if (item.id == item_id && !item.name.empty()) return item.name;
        }
    }
    return std::format("Item #{}", item_id);
}

template <class UiT> void BindUiText(const UiT& ui, const char* key, const Str& value) noexcept {
    sdk::UIValue binding{};
    binding.kind = sdk::kUIText;
    binding.text = value.c_str();
    (void)ui.SetValue(key, binding);
}

template <class UiT> void BindUiText(const UiT& ui, const Str& key, const Str& value) noexcept {
    BindUiText(ui, key.c_str(), value);
}

template <class UiT> void BindUiText(const UiT& ui, const char* key, const char* value) noexcept {
    sdk::UIValue binding{};
    binding.kind = sdk::kUIText;
    binding.text = value != nullptr ? value : "";
    (void)ui.SetValue(key, binding);
}

template <class UiT> void BindUiText(const UiT& ui, const Str& key, const char* value) noexcept {
    BindUiText(ui, key.c_str(), value);
}

template <class UiT> void BindUiInt(const UiT& ui, const char* key, i64 value) noexcept {
    sdk::UIValue binding{};
    binding.kind = sdk::kUIInt;
    binding.integer = value;
    (void)ui.SetValue(key, binding);
}

template <class UiT> void BindUiInt(const UiT& ui, const Str& key, i64 value) noexcept {
    BindUiInt(ui, key.c_str(), value);
}

template <class UiT> void BindUiBool(const UiT& ui, const char* key, bool value) noexcept {
    sdk::UIValue binding{};
    binding.kind = sdk::kUIBool;
    binding.flag = value;
    (void)ui.SetValue(key, binding);
}

template <class UiT> void BindUiBool(const UiT& ui, const Str& key, bool value) noexcept {
    BindUiBool(ui, key.c_str(), value);
}

[[nodiscard]] Str DecodeRetailSummaryName(const u8 (&raw)[5]) {
    Str out;
    out.reserve(5u);
    for (const u8 b : raw) {
        if (b == 0u || b == 0xFFu) break;
        if (b >= 0x20u && b < 0x7Fu) out.push_back(static_cast<char>(b));
    }
    return out;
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
    const bof3::core::ScopedActiveRules active_rules{&m_runtime.Rules(), m_enhanced.vanilla_caps};
    if (m_achievements.TotalCount() == 0u) extras::RegisterBof3Achievements(m_achievements);
    constexpr usize kInitialUnlockedScratch = 16u;
    m_unlocked_scratch.reserve(kInitialUnlockedScratch);
    AttachContentFromServices(services);
    EnsureDefaultParty();
    InitializeModdingAndAudio(services);
    EnforceRuntimeRuleLimits();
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
    SeedInitialUiBindings(services);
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
    const bof3::core::ScopedActiveRules active_rules{&m_runtime.Rules(), m_enhanced.vanilla_caps};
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

void SceneHost::EnforceRuntimeRuleLimits() {
    if (!m_rules_registered) return;
    const auto* rules = &m_runtime.Rules();

    // 1. bof3.party_limit
    const f64 base_party_limit =
        m_enhanced.vanilla_caps ? 3.0 : static_cast<f64>(m_enhanced.party_limit > 0u ? m_enhanced.party_limit : 3u);
    const auto party_rule = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.party_limit"}, base_party_limit);
    if (!party_rule.cancelled && std::isfinite(party_rule.value) && party_rule.value >= 1.0) {
        constexpr f64 kMaxPartyLimit = 16.0;
        const u32 target_limit = static_cast<u32>(std::clamp(std::floor(party_rule.value), 1.0, kMaxPartyLimit));
        if (target_limit != m_enhanced.party_limit || m_roster.active_members.size() > target_limit) {
            SetPartyLimit(target_limit);
        }
    }

    // 2. bof3.gear_slot_limit
    const f64 base_gear_slots = static_cast<f64>(menu::kRetailEquipSlotCount);
    const auto gear_rule = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.gear_slot_limit"}, base_gear_slots);
    if (!gear_rule.cancelled && std::isfinite(gear_rule.value) && gear_rule.value >= 1.0) {
        constexpr f64 kMaxGearSlots = 64.0;
        const usize slot_cap = static_cast<usize>(std::clamp(std::floor(gear_rule.value), 1.0, kMaxGearSlots));
        const auto enforce_slots = [&](Span<const CharacterId> members) {
            for (const CharacterId id : members) {
                auto* ch = m_roster.Find(id);
                if (ch == nullptr) continue;
                while (ch->unique_gear.slots.size() > slot_cap) {
                    (void)party::UnequipSlot(*ch, m_inventory, ch->unique_gear.slots.back().slot_id);
                }
            }
        };
        enforce_slots(m_roster.active_members);
        enforce_slots(m_roster.reserve_members);
    }

    // 3. bof3.stack_limit
    const f64 base_stack_limit = m_enhanced.vanilla_caps ? 99.0 : 9999.0;
    const auto stack_rule = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.stack_limit"}, base_stack_limit);
    if (!stack_rule.cancelled && std::isfinite(stack_rule.value) && stack_rule.value >= 1.0) {
        constexpr f64 kMaxStackCap = 9999999.0;
        const i64 cap = static_cast<i64>(std::clamp(std::floor(stack_rule.value), 1.0, kMaxStackCap));
        const bool constrained = m_enhanced.vanilla_caps || std::abs(stack_rule.value - base_stack_limit) > 0.5;
        for (auto& st : m_inventory.stacks) {
            st.max_stack = constrained ? cap : party::kUnboundStackCap;
            if (st.quantity > cap) st.quantity = cap;
        }
    }

    // 4. bof3.zenny_limit
    const f64 base_zenny_limit =
        m_enhanced.vanilla_caps ? 9999999.0 : static_cast<f64>(std::max<i64>(m_inventory.currency, 999999999LL));
    const auto zenny_rule = bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.zenny_limit"}, base_zenny_limit);
    if (!zenny_rule.cancelled && std::isfinite(zenny_rule.value) && zenny_rule.value >= 0.0) {
        const i64 max_zenny = static_cast<i64>(
            std::clamp(std::floor(zenny_rule.value), 0.0, static_cast<f64>(std::numeric_limits<i64>::max() / 2)));
        if (m_inventory.currency > max_zenny) m_inventory.currency = max_zenny;
    }

    // 5. bof3.village_food_limit
    const f64 base_food_limit = m_enhanced.vanilla_caps ? 99.0 : 999.0;
    const auto food_rule =
        bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.village_food_limit"}, base_food_limit);
    u32 food_cap = static_cast<u32>(base_food_limit);
    if (!food_rule.cancelled && std::isfinite(food_rule.value) && food_rule.value >= 0.0) {
        constexpr f64 kMaxFoodCap = 999999.0;
        food_cap = static_cast<u32>(std::clamp(std::floor(food_rule.value), 0.0, kMaxFoodCap));
        if (m_minigame_state.fairy_village.food_stock > food_cap) {
            m_minigame_state.fairy_village.food_stock = food_cap;
        }
    }

    // 6. bof3.village_fairy_limit
    constexpr u32 kVanillaFairyCap = 20u;
    const f64 base_fairy_limit = static_cast<f64>(m_enhanced.vanilla_caps ? kVanillaFairyCap : field::kRetailFairyCap);
    const auto fairy_rule =
        bof3::core::EvaluateLuauRule(rules, ::core::StrID{"bof3.village_fairy_limit"}, base_fairy_limit);
    usize fairy_cap = static_cast<usize>(base_fairy_limit);
    if (!fairy_rule.cancelled && std::isfinite(fairy_rule.value) && fairy_rule.value >= 1.0) {
        constexpr f64 kMaxFairyCap = 999.0;
        fairy_cap = static_cast<usize>(std::clamp(std::floor(fairy_rule.value), 1.0, kMaxFairyCap));
        if (m_minigame_state.fairy_village.roster.size() > fairy_cap) {
            m_minigame_state.fairy_village.roster.resize(fairy_cap);
        }
    }

    if (auto* village = std::get_if<FairyVillageScene>(&m_scene)) {
        village->controller.SetVanillaCap(fairy_cap <= kVanillaFairyCap);
        if (village->controller.FoodStock() > food_cap || village->controller.FairyCount() > fairy_cap) {
            auto st = village->controller.ExportState();
            st.food_stock = std::min(st.food_stock, food_cap);
            if (st.roster.size() > fairy_cap) st.roster.resize(fairy_cap);
            village->controller.ImportState(st);
        }
    }
}

void SceneHost::StepSingleTick(u32 held, u32 pressed, u32 repeated, f32 move_x, f32 move_y, f32 look_x, f32 look_y,
                               f64 fixed_dt) {
    const bof3::core::ScopedActiveRules active_rules{&m_runtime.Rules(), m_enhanced.vanilla_caps};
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
    EnforceRuntimeRuleLimits();
}

void SceneHost::SeedInitialUiBindings(const sdk::HostServiceTable* services) {
    if (services == nullptr) return;
    const auto ui = sdk::HostServices{services}.UI();
    BindUiText(ui, "theme.id", m_ui_theme_id);
    BindUiText(ui, "theme.label", m_ui_theme_id == "bof3.modern" ? "Modern" : "Classic");
    BindUiText(ui, "title.heading", "Breath of Fire III");
    BindUiText(ui, "title.stage", "Title");

    const Str area_name = (m_current_area != nullptr && !m_current_area->display_name.empty())
                              ? m_current_area->display_name
                              : Str{"Dauna Mine"};
    BindUiText(ui, "field.area_name", area_name);
    BindUiText(ui, "field.play_clock", FormatPlayClock(m_play_seconds));
    BindUiInt(ui, "field.currency", m_inventory.currency);

    BindUiBool(ui, "battle.boss.active", false);
    BindUiText(ui, "battle.boss.name", "");
    BindUiInt(ui, "battle.boss.phase", 1);
    BindUiInt(ui, "battle.boss.phase_total", 1);
    BindUiInt(ui, "battle.boss.hp", 0);
    BindUiInt(ui, "battle.boss.max_hp", 1);
    BindUiInt(ui, "battle.boss.hp_percent", 0);
    BindUiInt(ui, "battle.enemies.size", 0);
    BindUiInt(ui, "battle.dragon_genes.size", 0);

    BindUiInt(ui, "camp.items.size", 0);
    BindUiText(ui, "camp.active_tab", "Item");
    BindUiText(ui, "camp.status", "");

    BindUiText(ui, "shop.title", "Shop");
    BindUiBool(ui, "shop.confirm_open", false);
    BindUiText(ui, "shop.status", "");
    BindUiInt(ui, "shop.items.size", 0);

    BindUiText(ui, "dialogue.speaker", "");
    BindUiText(ui, "dialogue.body", "");
    BindUiInt(ui, "dialogue.choices.size", 0);

    BindUiText(ui, "fishing.spot_name", "Fishing Spot");
    BindUiText(ui, "fishing.state", "Ready");
    BindUiText(ui, "fishing.depth", "0.0m");
    BindUiInt(ui, "fishing.points", 0);
    BindUiText(ui, "fishing.rod_name", "Bamboo Rod");
    BindUiText(ui, "fishing.lure_name", "Wooden Rod");
    BindUiText(ui, "fishing.tension", "0%");

    BindUiInt(ui, "fairy.population", static_cast<i64>(m_minigame_state.fairy_village.roster.size()));
    BindUiInt(ui, "fairy.culture", static_cast<i64>(m_minigame_state.fairy_village.culture));
    BindUiInt(ui, "fairy.food", static_cast<i64>(m_minigame_state.fairy_village.food_stock));
    BindUiInt(ui, "fairy.active_jobs", 0);
    BindUiInt(ui, "fairy.expeditions", static_cast<i64>(m_minigame_state.fairy_village.active_expeditions.size()));

    BindUiText(ui, "world.region_name", "World Map");
    BindUiText(ui, "world.vehicle", "On Foot");
    BindUiText(ui, "world.nearest_name", "Open Wilds");
    BindUiText(ui, "world.coords", "0, 0");
    BindUiBool(ui, "world.desert_active", false);
    BindUiInt(ui, "world.desert_water", 0);
    BindUiInt(ui, "world.nodes.size", 0);

    BindUiText(ui, "save.heading", "Memory Card Browser");
    BindUiText(ui, "save.port_label", "Port 1");
    BindUiInt(ui, "save.selected_slot", 1);
    BindUiText(ui, "save.status", "Select a slot to Load or Save");
    BindUiInt(ui, "save_slots.size", 0);

    const Str res_str = std::format("{}x{}", m_viewport_w, m_viewport_h);
    BindUiText(ui, "settings.resolution", res_str);
    BindUiText(ui, "settings.master_volume", m_mono_sound ? "100% (Mono)" : "100% (Stereo)");
    BindUiText(ui, "settings.haptics_enabled", m_vibration ? "On" : "Off");
    BindUiText(ui, "settings.backend_name", "Document UI");
    BindUiInt(ui, "mods.size", 0);
    BindUiInt(ui, "notifications.size", 0);

    usize party_idx = 0u;
    for (const CharacterId id : m_roster.active_members) {
        const auto* ch = m_roster.Find(id);
        if (ch == nullptr) continue;
        const Str prefix = std::format("party[{}].", party_idx++);
        const Str name = MemberDisplayName(ch->identity);
        const i64 max_hp = std::max<i64>(1, ch->stats.max_hp > 0 ? ch->stats.max_hp : ch->base.max_hp);
        const i64 max_ap = std::max<i64>(1, ch->stats.max_ap > 0 ? ch->stats.max_ap : ch->base.max_ap);
        BindUiText(ui, prefix + "name", name);
        BindUiText(ui, prefix + "portrait_tag", MakePortraitTag(name));
        BindUiInt(ui, prefix + "level", std::max<i64>(1, ch->progression.level));
        BindUiInt(ui, prefix + "hp", std::max<i64>(0, ch->vitals.hp));
        BindUiInt(ui, prefix + "max_hp", max_hp);
        BindUiInt(ui, prefix + "hp_percent", SafePercent(ch->vitals.hp, max_hp));
        BindUiInt(ui, prefix + "ap", std::max<i64>(0, ch->vitals.ap));
        BindUiInt(ui, prefix + "max_ap", max_ap);
        BindUiInt(ui, prefix + "ap_percent", SafePercent(ch->vitals.ap, max_ap));
    }
    BindUiInt(ui, "party.size", static_cast<i64>(party_idx));
}

void SceneHost::SyncReplacementUi(u32 mask) {
    const auto ui = sdk::HostServices{m_services}.UI();
    const u32 avail = mask | m_auto_hidden_ui_screens;
    const auto* title = std::get_if<TitleScene>(&m_scene);
    const auto* field = std::get_if<FieldScene>(&m_scene);
    const auto* battle = std::get_if<BattleScene>(&m_scene);
    const auto* camp = std::get_if<CampSceneState>(&m_scene);
    const auto* menu_scene = std::get_if<MenuScene>(&m_scene);
    const auto* shop = std::get_if<ShopScene>(&m_scene);
    const auto* wm = std::get_if<WorldMapScene>(&m_scene);
    const auto* fishing = std::get_if<FishingScene>(&m_scene);
    const auto* village = std::get_if<FairyVillageScene>(&m_scene);

    if (field == nullptr && title == nullptr) {
        m_ui_settings_overlay_open = false;
    }

    const auto sync_visibility = [&](u32 bit, const char* screen_id, bool active) {
        if (!active && (mask & bit) != 0u) {
            if (ui.HideScreen(screen_id)) m_auto_hidden_ui_screens |= bit;
        } else if (active && (m_auto_hidden_ui_screens & bit) != 0u) {
            if (ui.ShowScreen(screen_id)) m_auto_hidden_ui_screens &= ~bit;
        }
    };

    const bool camp_dialogue_active = camp != nullptr && !camp->scene.ActiveDialogue().empty();
    const bool dialogue_active = (field != nullptr && field->dialogue_box.Active()) || camp_dialogue_active;
    const bool title_root_active = title != nullptr && !m_ui_settings_overlay_open &&
                                   (title->overlay.Stage() == ui::title::TitleStage::TitleScreen ||
                                    title->overlay.Stage() == ui::title::TitleStage::StartMenu);
    const bool settings_active =
        (title != nullptr && title->overlay.Stage() == ui::title::TitleStage::Config) || m_ui_settings_overlay_open;
    const bool save_browser_active = title != nullptr && title->overlay.Stage() == ui::title::TitleStage::LoadBrowser;

    sync_visibility(kFieldHud, "field_hud", field != nullptr && !m_ui_settings_overlay_open);
    sync_visibility(kBattleHud, "battle_hud", battle != nullptr);
    sync_visibility(kCampMenu, "camp_menu", menu_scene != nullptr);
    sync_visibility(kDialogue, "dialogue_overlay", dialogue_active);
    sync_visibility(kShopMenu, "shop_menu", shop != nullptr);
    sync_visibility(kTitleScreen, "title_screen", title_root_active);
    sync_visibility(kSettingsScreen, "settings_and_mods", settings_active);
    sync_visibility(kWorldMap, "world_map", wm != nullptr);
    sync_visibility(kFishingHud, "fishing_hud", fishing != nullptr);
    sync_visibility(kFairyVillage, "fairy_village", village != nullptr);
    sync_visibility(kSaveBrowser, "save_browser", save_browser_active);

    BindUiText(ui, "theme.id", m_ui_theme_id);
    BindUiText(ui, "theme.label", m_ui_theme_id == "bof3.modern" ? "Modern" : "Classic");
    BindUiInt(ui, "field.currency", m_inventory.currency);
    BindUiText(ui, "field.play_clock", FormatPlayClock(m_play_seconds));

    if (m_toast.Active()) {
        const Str msg{m_toast.text.data(), m_toast.length};
        if (!msg.empty() && msg != m_last_pushed_toast) {
            m_last_pushed_toast = msg;
            (void)ui.Notify(0u, msg.c_str(), "", 3.5f);
        }
    } else if (!m_last_pushed_toast.empty()) {
        m_last_pushed_toast.clear();
    }

    const auto sync_party_from_roster = [&]() {
        usize idx = 0u;
        for (const CharacterId id : m_roster.active_members) {
            const auto* ch = m_roster.Find(id);
            if (ch == nullptr) continue;
            const Str prefix = std::format("party[{}].", idx++);
            const Str name = MemberDisplayName(ch->identity);
            const i64 max_hp = std::max<i64>(1, ch->stats.max_hp > 0 ? ch->stats.max_hp : ch->base.max_hp);
            const i64 max_ap = std::max<i64>(1, ch->stats.max_ap > 0 ? ch->stats.max_ap : ch->base.max_ap);
            BindUiText(ui, prefix + "name", name);
            BindUiText(ui, prefix + "portrait_tag", MakePortraitTag(name));
            BindUiInt(ui, prefix + "level", std::max<i64>(1, ch->progression.level));
            BindUiInt(ui, prefix + "hp", std::max<i64>(0, ch->vitals.hp));
            BindUiInt(ui, prefix + "max_hp", max_hp);
            BindUiInt(ui, prefix + "hp_percent", SafePercent(ch->vitals.hp, max_hp));
            BindUiInt(ui, prefix + "ap", std::max<i64>(0, ch->vitals.ap));
            BindUiInt(ui, prefix + "max_ap", max_ap);
            BindUiInt(ui, prefix + "ap_percent", SafePercent(ch->vitals.ap, max_ap));
        }
        BindUiInt(ui, "party.size", static_cast<i64>(idx));
    };

    const auto sync_save_slots = [&](bool all_slots, const save::MemoryCardBrowser* browser) {
        std::array<save::MemoryCardSlotInfo, save::kPs1MemCardSlotCount> inspected{};
        Span<const save::MemoryCardSlotInfo> slots{};
        if (browser != nullptr) {
            slots = browser->ActiveSlots();
        } else if (auto parsed = save::InspectMemoryCard(m_memcards[0], save::MemoryCardPort::Port1); parsed) {
            inspected = *parsed;
            slots = inspected;
        }
        usize row = 0u;
        const usize limit = all_slots ? slots.size() : std::min<usize>(slots.size(), 4u);
        for (usize i = 0u; i < slots.size(); ++i) {
            const auto& info = slots[i];
            if (!all_slots && row >= limit) break;
            const Str prefix = std::format("save_slots[{}].", row++);
            BindUiInt(ui, prefix + "index", static_cast<i64>(info.slot));
            if (info.occupied && info.is_bof3_save) {
                const Str decoded = DecodeRetailSummaryName(info.summary.name);
                const Str label = decoded.empty() ? Str{"Saved Game"} : decoded;
                const Str area = std::format("Lv.{}", static_cast<u32>(info.summary.level));
                const Str ptime = std::format("{:02}:{:02}:{:02}", static_cast<u32>(info.summary.play_clock.hours),
                                              static_cast<u32>(info.summary.play_clock.minutes),
                                              static_cast<u32>(info.summary.play_clock.seconds));
                BindUiText(ui, prefix + "label", label);
                BindUiText(ui, prefix + "area_name", area);
                BindUiText(ui, prefix + "play_time", ptime);
            } else {
                BindUiText(ui, prefix + "label", "Empty");
                BindUiText(ui, prefix + "area_name", "---");
                BindUiText(ui, prefix + "play_time", "00:00:00");
            }
            BindUiInt(ui, prefix + "mod_diff_count", 0);
        }
        BindUiInt(ui, "save_slots.size", static_cast<i64>(row));
    };

    const auto sync_dragon_genes = [&]() {
        usize row = 0u;
        const party::Character* ryu = nullptr;
        CharacterId ryu_id = kInvalidCharacterId;
        for (const CharacterId id : m_roster.active_members) {
            if (const auto* ch = m_roster.Find(id); ch != nullptr) {
                if (ResolvePartySpriteSlot(ch->identity) == 0u) {
                    ryu = ch;
                    ryu_id = id;
                    break;
                }
            }
        }
        if (ryu == nullptr && !m_roster.active_members.empty()) {
            ryu_id = m_roster.active_members.front();
            ryu = m_roster.Find(ryu_id);
        }
        if (ryu != nullptr) {
            const auto unlocked = menu::CampMenu::CollectUnlockedGenes(m_roster, ryu_id);
            for (const party::GeneId gid : unlocked) {
                const auto& def = m_story_audio->dragons.Gene(gid);
                const Str prefix = std::format("battle.dragon_genes[{}].", row++);
                BindUiInt(ui, prefix + "index", static_cast<i64>(static_cast<u8>(gid)));
                BindUiText(ui, prefix + "name", def.name.empty() ? Str{def.slug} : def.name);
                BindUiInt(ui, prefix + "ap_cost", static_cast<i64>(def.ap_cost));
            }
        }
        BindUiInt(ui, "battle.dragon_genes.size", static_cast<i64>(row));
    };

    if (title != nullptr) {
        if ((avail & kTitleScreen) != 0u) {
            const char* heading = title->overlay.Stage() == ui::title::TitleStage::StartMenu
                                      ? "Breath of Fire III - Start"
                                      : "Breath of Fire III";
            BindUiText(ui, "title.heading", heading);
            BindUiText(ui, "title.stage", TitleStageName(title->overlay.Stage()));
            sync_save_slots(false, &title->overlay.MemoryCards());
        }
        if (save_browser_active && (avail & kSaveBrowser) != 0u) {
            const auto& mc = title->overlay.MemoryCards();
            BindUiText(ui, "save.heading", "Memory Card Browser");
            BindUiText(ui, "save.port_label", mc.ActivePort() == save::MemoryCardPort::Port2 ? "Port 2" : "Port 1");
            BindUiInt(ui, "save.selected_slot", static_cast<i64>(mc.SelectedSlot()));
            BindUiText(ui, "save.status", "Select a Memory Card slot to Load");
            sync_save_slots(true, &mc);
        }
    }

    if (field != nullptr) {
        if ((avail & kFieldHud) != 0u) {
            const Str area_name = (m_current_area != nullptr && !m_current_area->display_name.empty())
                                      ? m_current_area->display_name
                                      : field->area_slug;
            BindUiText(ui, "field.area_name", area_name);
            sync_party_from_roster();
        }
        if ((avail & kDialogue) != 0u && field->dialogue_box.Active()) {
            const Str& spk = field->dialogue_box.Speaker();
            BindUiText(ui, "dialogue.speaker", spk.empty() ? Str{"Message"} : spk);
            BindUiText(ui, "dialogue.body", field->dialogue_box.VisiblePageText());
            const auto choices = field->dialogue_box.Choices();
            for (usize i = 0u; i < choices.size(); ++i) {
                BindUiText(ui, std::format("dialogue.choices[{}]", i), choices[i]);
            }
            BindUiInt(ui, "dialogue.choices.size", static_cast<i64>(choices.size()));
        }
    } else if (camp_dialogue_active && (avail & kDialogue) != 0u) {
        BindUiText(ui, "dialogue.speaker", "Camp");
        BindUiText(ui, "dialogue.body", camp->scene.ActiveDialogue());
        BindUiInt(ui, "dialogue.choices.size", 0);
    }

    if (battle != nullptr && (avail & kBattleHud) != 0u) {
        // Party roster from live battle combatants.
        usize party_row = 0u;
        for (const BattlerId id : battle->allies) {
            const auto* b = battle->roster.Find(id);
            if (b == nullptr) continue;
            const Str prefix = std::format("party[{}].", party_row++);
            const Str name = MemberDisplayName(battle->roster, id);
            const i64 max_hp = std::max<i64>(1, b->stats.max_hp > 0 ? b->stats.max_hp : b->base.max_hp);
            const i64 max_ap = std::max<i64>(1, b->stats.max_ap > 0 ? b->stats.max_ap : b->base.max_ap);
            i64 level = 1;
            if (b->source_character.has_value()) {
                if (const auto* src_ch = m_roster.Find(*b->source_character); src_ch != nullptr) {
                    level = std::max<i64>(1, src_ch->progression.level);
                }
            }
            BindUiText(ui, prefix + "name", name);
            BindUiText(ui, prefix + "portrait_tag", MakePortraitTag(name));
            BindUiInt(ui, prefix + "level", level);
            BindUiInt(ui, prefix + "hp", std::max<i64>(0, b->vitals.hp));
            BindUiInt(ui, prefix + "max_hp", max_hp);
            BindUiInt(ui, prefix + "hp_percent", SafePercent(b->vitals.hp, max_hp));
            BindUiInt(ui, prefix + "ap", std::max<i64>(0, b->vitals.ap));
            BindUiInt(ui, prefix + "max_ap", max_ap);
            BindUiInt(ui, prefix + "ap_percent", SafePercent(b->vitals.ap, max_ap));
        }
        BindUiInt(ui, "party.size", static_cast<i64>(party_row));

        // Enemy roster + boss bar (gated strictly on registered boss encounters, matching Classic HUD).
        const bool is_boss_encounter = m_story_audio->bosses.Find(battle->encounter_id) != nullptr;
        usize enemy_row = 0u;
        const battle::BattleActor* boss_battler = nullptr;
        Str boss_name{};
        for (usize i = 0u; i < battle->enemies.size(); ++i) {
            const BattlerId eid = battle->enemies[i];
            const auto* eb = battle->roster.Find(eid);
            if (eb == nullptr) continue;
            Str ename = (i < battle->enemy_defs.size() && !battle->enemy_defs[i].name.empty())
                            ? battle->enemy_defs[i].name
                            : MemberDisplayName(battle->roster, eid);
            if (boss_battler == nullptr && is_boss_encounter) {
                boss_battler = eb;
                boss_name = ename;
            }
            const Str prefix = std::format("battle.enemies[{}].", enemy_row++);
            const i64 max_hp = std::max<i64>(1, eb->stats.max_hp > 0 ? eb->stats.max_hp : eb->base.max_hp);
            BindUiInt(ui, prefix + "index", static_cast<i64>(i));
            BindUiText(ui, prefix + "name", ename);
            BindUiInt(ui, prefix + "hp", std::max<i64>(0, eb->vitals.hp));
            BindUiInt(ui, prefix + "max_hp", max_hp);
            BindUiInt(ui, prefix + "hp_percent", SafePercent(eb->vitals.hp, max_hp));
        }
        BindUiInt(ui, "battle.enemies.size", static_cast<i64>(enemy_row));

        const bool boss_active = boss_battler != nullptr;
        BindUiBool(ui, "battle.boss.active", boss_active);
        if (boss_active) {
            const i64 boss_max_hp = std::max<i64>(1, boss_battler->stats.max_hp > 0 ? boss_battler->stats.max_hp
                                                                                    : boss_battler->base.max_hp);
            const i64 phase_num = std::max<i64>(1, static_cast<i64>(battle->boss_ctx.phase_tier));
            BindUiText(ui, "battle.boss.name", boss_name);
            BindUiInt(ui, "battle.boss.phase", phase_num);
            BindUiInt(ui, "battle.boss.phase_total", std::max<i64>(phase_num, 3));
            BindUiInt(ui, "battle.boss.hp", std::max<i64>(0, boss_battler->vitals.hp));
            BindUiInt(ui, "battle.boss.max_hp", boss_max_hp);
            BindUiInt(ui, "battle.boss.hp_percent", SafePercent(boss_battler->vitals.hp, boss_max_hp));
        } else {
            BindUiText(ui, "battle.boss.name", "");
            BindUiInt(ui, "battle.boss.phase", 1);
            BindUiInt(ui, "battle.boss.phase_total", 1);
            BindUiInt(ui, "battle.boss.hp", 0);
            BindUiInt(ui, "battle.boss.max_hp", 1);
            BindUiInt(ui, "battle.boss.hp_percent", 0);
        }

        sync_dragon_genes();
    }

    if (menu_scene != nullptr && (avail & kCampMenu) != 0u) {
        sync_party_from_roster();
        sync_dragon_genes();
        sync_save_slots(false, nullptr);
        BindUiText(ui, "camp.active_tab", Str{menu::CampMenu::TabName(menu_scene->camp_menu.ActiveTab())});
        BindUiText(ui, "camp.status", menu_scene->camp_menu.StatusText());
        usize item_row = 0u;
        for (const auto& stack : m_inventory.stacks) {
            if (stack.quantity <= 0) continue;
            const Str prefix = std::format("camp.items[{}].", item_row);
            BindUiInt(ui, prefix + "index", static_cast<i64>(item_row));
            BindUiText(ui, prefix + "name", ResolveStackDisplayName(m_content, stack.item_id));
            BindUiInt(ui, prefix + "count", stack.quantity);
            ++item_row;
        }
        BindUiInt(ui, "camp.items.size", static_cast<i64>(item_row));
    }

    if (shop != nullptr && (avail & kShopMenu) != 0u) {
        const auto mode = shop->controller.Mode();
        const char* title_str = "Shop";
        if (mode == menu::ShopMode::ManilloBarter) {
            title_str = "Manillo Barter Shop";
        } else if (mode == menu::ShopMode::InoculationMember || mode == menu::ShopMode::InoculationType ||
                   mode == menu::ShopMode::InoculationConfirm) {
            title_str = "Inoculation Clinic";
        } else if (!shop->controller.IsBuying()) {
            title_str = "Shop - Sell";
        } else {
            title_str = "Shop - Buy";
        }
        BindUiText(ui, "shop.title", title_str);
        BindUiBool(ui, "shop.confirm_open",
                   mode == menu::ShopMode::Confirm || mode == menu::ShopMode::InoculationConfirm);
        BindUiText(ui, "shop.status", shop->controller.StatusText());
        const auto listings = shop->controller.Listings();
        for (usize i = 0u; i < listings.size(); ++i) {
            const auto& entry = listings[i];
            const Str prefix = std::format("shop.items[{}].", i);
            const ::core::StrID stack_id = menu::ShopController::ItemStackId(entry.category, entry.item_id);
            BindUiInt(ui, prefix + "index", static_cast<i64>(i));
            BindUiText(ui, prefix + "name", ResolveItemDisplayName(m_content, entry.category, entry.item_id));
            BindUiInt(ui, prefix + "count", party::StackCount(m_inventory, stack_id));
            BindUiInt(ui, prefix + "price", entry.unit_price);
        }
        BindUiInt(ui, "shop.items.size", static_cast<i64>(listings.size()));
    }

    if (fishing != nullptr && (avail & kFishingHud) != 0u) {
        const auto& fc = fishing->controller;
        BindUiText(ui, "fishing.spot_name", std::format("Fishing Spot #{}", fishing->spot_index + 1u));
        BindUiText(ui, "fishing.state", FishingPhaseLabel(fc.Phase()));
        BindUiText(ui, "fishing.depth", std::format("{:.1f}m", fc.LureDepth() * 10.0f));
        BindUiInt(ui, "fishing.points", static_cast<i64>(fc.TotalPoints()));
        BindUiText(ui, "fishing.rod_name", ResolveItemDisplayName(m_content, 0u, fc.SelectedRodId()));
        BindUiText(ui, "fishing.lure_name", ResolveItemDisplayName(m_content, 0u, fc.SelectedLureId()));
        BindUiText(ui, "fishing.tension",
                   std::format("{}%", static_cast<i64>(std::clamp(fc.Tension() * 100.0f, 0.0f, 100.0f))));
    }

    if (village != nullptr && (avail & kFairyVillage) != 0u) {
        const auto& vc = village->controller;
        i64 active_jobs = 0;
        for (const auto& f : vc.Fairies()) {
            if (f.job != field::FairyJob::Idle) ++active_jobs;
        }
        BindUiInt(ui, "fairy.population", static_cast<i64>(vc.FairyCount()));
        BindUiInt(ui, "fairy.culture", static_cast<i64>(vc.Culture()));
        BindUiInt(ui, "fairy.food", static_cast<i64>(vc.FoodStock()));
        BindUiInt(ui, "fairy.active_jobs", active_jobs);
        BindUiInt(ui, "fairy.expeditions", static_cast<i64>(vc.ActiveExpeditions().size()));
    }

    if (wm != nullptr && (avail & kWorldMap) != 0u) {
        const auto& wc = wm->controller;
        const Str region_name = (wc.ActiveFieldMap() != nullptr && !wc.ActiveFieldMap()->display_name.empty())
                                    ? wc.ActiveFieldMap()->display_name
                                    : std::format("World Region {}", wc.ActiveRegionIndex() + 1u);
        const auto* nearest = wc.NearestNode();
        const Vec3 pos = wc.LeaderPosition();
        BindUiText(ui, "world.region_name", region_name);
        BindUiText(ui, "world.vehicle", WorldVehicleLabel(wc.Vehicle()));
        BindUiText(ui, "world.nearest_name",
                   (nearest != nullptr && !nearest->label.empty()) ? nearest->label : Str{"Open Wilds"});
        BindUiText(ui, "world.coords", std::format("{:.0f}, {:.0f}", pos.x, pos.z));
        BindUiBool(ui, "world.desert_active", wc.IsDesertRegion());
        BindUiInt(ui, "world.desert_water", static_cast<i64>(wc.DesertNav().water));
        const auto nodes = wc.Nodes();
        usize row = 0u;
        for (usize i = 0u; i < nodes.size(); ++i) {
            if (!nodes[i].discovered) continue;
            const Str prefix = std::format("world.nodes[{}].", row++);
            BindUiInt(ui, prefix + "index", static_cast<i64>(i));
            BindUiText(ui, prefix + "name",
                       nodes[i].label.empty() ? std::format("Area {:03}", nodes[i].area_id) : nodes[i].label);
            BindUiInt(ui, prefix + "area_id", static_cast<i64>(nodes[i].area_id));
        }
        BindUiInt(ui, "world.nodes.size", static_cast<i64>(row));
    }

    if (settings_active && (avail & kSettingsScreen) != 0u) {
        BindUiText(ui, "settings.resolution", std::format("{}x{}", m_viewport_w, m_viewport_h));
        BindUiText(ui, "settings.master_volume", m_mono_sound ? "100% (Mono)" : "100% (Stereo)");
        BindUiText(ui, "settings.haptics_enabled", m_vibration ? "On" : "Off");
        BindUiText(ui, "settings.backend_name", "Document UI");
        sync_save_slots(false, title != nullptr ? &title->overlay.MemoryCards() : nullptr);
        usize mod_row = 0u;
        if (m_loaded_mod_names.empty()) {
            BindUiText(ui, "mods[0].name", "bof3.base");
            BindUiText(ui, "mods[0].version", "1.0.0");
            BindUiText(ui, "mods[0].enabled", "Active");
            mod_row = 1u;
        } else {
            for (const Str& mod_name : m_loaded_mod_names) {
                const Str prefix = std::format("mods[{}].", mod_row++);
                BindUiText(ui, prefix + "name", mod_name);
                BindUiText(ui, prefix + "version", "1.0.0");
                BindUiText(ui, prefix + "enabled", "Active");
            }
        }
        BindUiInt(ui, "mods.size", static_cast<i64>(mod_row));
    }
}

void SceneHost::HandleUiAction(const sdk::UiActionEvent& action, u32& pressed) {
    const u64 h = action.element_hash;
    // Theme toggle works from both Title and Settings screens.
    if (h == ::core::Fnv1a64Str("settings-theme-classic")) {
        m_ui_theme_id = "bof3.classic";
        PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (h == ::core::Fnv1a64Str("settings-theme-modern")) {
        m_ui_theme_id = "bof3.modern";
        PlaySfxCue(sfx::kConfirm);
        return;
    }
    if (h == ::core::Fnv1a64Str("title-theme-toggle")) {
        m_ui_theme_id = (m_ui_theme_id == "bof3.classic") ? Str{"bof3.modern"} : Str{"bof3.classic"};
        PlaySfxCue(sfx::kConfirm);
        return;
    }

    if (action.screen_id == kSettingsScreen) {
        if (h == ::core::Fnv1a64Str("settings-close")) {
            m_ui_settings_overlay_open = false;
            if (auto* title = std::get_if<TitleScene>(&m_scene);
                title != nullptr && title->overlay.Stage() == ui::title::TitleStage::Config) {
                pressed |= sdk::kInputCancel;
            }
            PlaySfxCue(sfx::kCancel);
        } else if (h == ::core::Fnv1a64Str("settings-backend-switch")) {
            m_mono_sound = !m_mono_sound;
            SyncAudioMix();
            PlaySfxCue(sfx::kConfirm);
        } else if (h == ::core::Fnv1a64Str("system-accessibility")) {
            m_vibration = !m_vibration;
            PlaySfxCue(sfx::kConfirm);
        } else if (h == ::core::Fnv1a64Str("settings-load-slot") && action.value_i64 >= 1) {
            m_ui_settings_overlay_open = false;
            (void)LoadFromSlot(static_cast<u32>(action.value_i64));
        }
        return;
    }

    if (action.screen_id == kTitleScreen) {
        if (auto* title = std::get_if<TitleScene>(&m_scene)) {
            if (h == ::core::Fnv1a64Str("title-new-game")) {
                m_scene_number = kOpeningDaunaScene;
                m_scene_step = 0u;
                m_story.scene = m_scene_number;
                m_story.step = m_scene_step;
                m_active_scenario_id = story::Id(story::Chapter::DaunaMine);
                m_scenario_state = {};
                m_scenario_state.scenario_id = static_cast<u8>(m_active_scenario_id);
                m_scenario_state.step = 0u;
                PlaySfxCue(sfx::kConfirm);
                EnterField(kDaunaMineAreaId, "area024");
            } else if (h == ::core::Fnv1a64Str("title-continue")) {
                PlaySfxCue(sfx::kConfirm);
                if (!QuickLoad()) {
                    pressed |= sdk::kInputDown | sdk::kInputConfirm;
                }
            } else if (h == ::core::Fnv1a64Str("title-settings")) {
                m_ui_settings_overlay_open = true;
                PlaySfxCue(sfx::kConfirm);
            } else if (h == ::core::Fnv1a64Str("title-load-slot") && action.value_i64 >= 1) {
                PlaySfxCue(sfx::kConfirm);
                (void)LoadFromSlot(static_cast<u32>(action.value_i64), title->overlay.MemoryCards().ActivePort());
            }
        }
        return;
    }

    if (action.screen_id == kSaveBrowser) {
        if (auto* title = std::get_if<TitleScene>(&m_scene)) {
            auto& mc = title->overlay.MemoryCards();
            if (h == ::core::Fnv1a64Str("save-port-1")) {
                mc.SelectPort(save::MemoryCardPort::Port1);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("save-port-2")) {
                mc.SelectPort(save::MemoryCardPort::Port2);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("save-slot-select") && action.value_i64 >= 1 &&
                       action.value_i64 <= static_cast<i64>(save::kPs1MemCardSlotCount)) {
                mc.SelectSlot(static_cast<u32>(action.value_i64));
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("save-load-selected")) {
                PlaySfxCue(sfx::kConfirm);
                (void)LoadFromSlot(mc.SelectedSlot(), mc.ActivePort());
            } else if (h == ::core::Fnv1a64Str("save-delete-selected")) {
                (void)mc.DeleteSelected();
                PlaySfxCue(sfx::kCancel);
            } else if (h == ::core::Fnv1a64Str("save-back")) {
                pressed |= sdk::kInputCancel;
                PlaySfxCue(sfx::kCancel);
            }
        }
        return;
    }

    if (action.screen_id == kDialogue) {
        if (auto* field = std::get_if<FieldScene>(&m_scene); field != nullptr && field->dialogue_box.Active()) {
            if (h == ::core::Fnv1a64Str("dialogue-next")) {
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("dialogue-choice")) {
                const usize desired = action.value_i64 > 0 ? static_cast<usize>(action.value_i64) : 0u;
                const usize current = field->dialogue_box.SelectedChoice();
                if (desired > current) {
                    pressed |= sdk::kInputDown;
                } else if (desired < current) {
                    pressed |= sdk::kInputUp;
                } else {
                    pressed |= sdk::kInputConfirm;
                }
            }
        } else if (std::holds_alternative<CampSceneState>(m_scene) && h == ::core::Fnv1a64Str("dialogue-next")) {
            pressed |= sdk::kInputConfirm;
        }
        return;
    }

    if (action.screen_id == kFieldHud) {
        if (const auto* field = std::get_if<FieldScene>(&m_scene); field != nullptr && !field->dialogue_box.Active()) {
            if (h == ::core::Fnv1a64Str("field-open-camp")) {
                pressed |= sdk::kInputMenu;
            } else if (h == ::core::Fnv1a64Str("field-open-settings")) {
                m_ui_settings_overlay_open = true;
                PlaySfxCue(sfx::kConfirm);
            }
        }
        return;
    }

    if (action.screen_id == kBattleHud) {
        if (auto* battle = std::get_if<BattleScene>(&m_scene);
            battle != nullptr && battle->phase == BattlePhase::Command) {
            if (h == ::core::Fnv1a64Str("battle-cmd-attack")) {
                battle->submenu_open = false;
                battle->ring.Reset();
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("battle-cmd-ability")) {
                PopulateSubmenu(*this, *battle, false);
                PlaySfxCue(sfx::kConfirm);
            } else if (h == ::core::Fnv1a64Str("battle-cmd-item")) {
                PopulateSubmenu(*this, *battle, true);
                PlaySfxCue(sfx::kConfirm);
            } else if (h == ::core::Fnv1a64Str("battle-cmd-gene")) {
                PopulateSubmenu(*this, *battle, false);
                PlaySfxCue(sfx::kConfirm);
            } else if (h == ::core::Fnv1a64Str("battle-cmd-defend")) {
                battle->submenu_open = false;
                battle->ring.Reset();
                pressed |= sdk::kInputLeft | sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("battle-select-enemy")) {
                if (action.value_i64 >= 0 && static_cast<usize>(action.value_i64) < battle->enemies.size()) {
                    const BattlerId target = battle->enemies[static_cast<usize>(action.value_i64)];
                    const BattlerId actor = battle->active_actor_index < battle->allies.size()
                                                ? battle->allies[battle->active_actor_index]
                                                : kInvalidBattlerId;
                    if (actor != kInvalidBattlerId) {
                        battle->committed.emplace_back(
                            actor, CommandChoice{.kind = ActionKind::Attack, .action_id = 0u, .target = target});
                        ++battle->active_actor_index;
                        PlaySfxCue(sfx::kConfirm);
                    }
                }
            } else if (h == ::core::Fnv1a64Str("battle-select-gene") && action.value_i64 >= 0 &&
                       action.value_i64 < static_cast<i64>(party::kDragonGeneCount)) {
                if (battle->selected_gene_count < party::kDragonMaxGenes) {
                    battle->selected_genes[battle->selected_gene_count++] =
                        static_cast<party::GeneId>(action.value_i64);
                    PlaySfxCue(sfx::kConfirm);
                }
            }
        }
        return;
    }

    if (action.screen_id == kCampMenu) {
        if (auto* menu_scene = std::get_if<MenuScene>(&m_scene)) {
            if (h == ::core::Fnv1a64Str("camp-tab-party")) {
                menu_scene->camp_menu.SelectTab(menu::CampMenuTab::Status);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("camp-tab-items")) {
                menu_scene->camp_menu.SelectTab(menu::CampMenuTab::Item);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("camp-tab-genes")) {
                menu_scene->camp_menu.SelectTab(menu::CampMenuTab::Status);
                menu_scene->camp_menu.SelectSubTab(menu::CampSubTab::DragonGenes);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("camp-tab-saves")) {
                menu_scene->camp_menu.SelectTab(menu::CampMenuTab::Config);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("camp-save-slot") && action.value_i64 >= 1) {
                if (SaveToSlot(static_cast<u32>(action.value_i64))) {
                    ShowToast(std::format("Saved to Slot {}", action.value_i64));
                    PlaySfxCue(sfx::kConfirm);
                }
            } else if (h == ::core::Fnv1a64Str("camp-use-item")) {
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("camp-close")) {
                pressed |= sdk::kInputCancel;
            }
        }
        return;
    }

    if (action.screen_id == kShopMenu) {
        if (auto* shop = std::get_if<ShopScene>(&m_scene)) {
            if (h == ::core::Fnv1a64Str("shop-tab-buy")) {
                if (m_content != nullptr) shop->controller.SetTab(menu::ShopTab::All, *m_content);
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("shop-tab-sell")) {
                pressed |= sdk::kInputRight;
                PlaySfxCue(sfx::kCursor);
            } else if (h == ::core::Fnv1a64Str("shop-select-item")) {
                if (m_content != nullptr && action.value_i64 >= 0 &&
                    static_cast<usize>(action.value_i64) < shop->controller.Listings().size()) {
                    const auto& item = shop->controller.Listings()[static_cast<usize>(action.value_i64)];
                    const bool ok = shop->controller.IsBuying()
                                        ? shop->controller.BuyItem(item.item_id, 1u, *m_content, m_inventory)
                                        : shop->controller.SellItem(item.item_id, 1u, *m_content, m_inventory);
                    PlaySfxCue(ok ? sfx::kConfirm : sfx::kError);
                }
            } else if (h == ::core::Fnv1a64Str("shop-confirm-yes")) {
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("shop-confirm-no") || h == ::core::Fnv1a64Str("shop-close")) {
                pressed |= sdk::kInputCancel;
            }
        }
        return;
    }

    if (action.screen_id == kFishingHud) {
        if (std::holds_alternative<FishingScene>(m_scene)) {
            if (h == ::core::Fnv1a64Str("fishing-cast")) {
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("fishing-lure")) {
                pressed |= sdk::kInputMenu;
            } else if (h == ::core::Fnv1a64Str("fishing-exit")) {
                pressed |= sdk::kInputCancel;
            }
        }
        return;
    }

    if (action.screen_id == kFairyVillage) {
        if (auto* village = std::get_if<FairyVillageScene>(&m_scene)) {
            if (h == ::core::Fnv1a64Str("fairy-assign")) {
                const auto fairies = village->controller.Fairies();
                if (!fairies.empty()) {
                    const usize idx = village->fairy_cursor % fairies.size();
                    const auto next_job =
                        fairies[idx].job == field::FairyJob::Hunt ? field::FairyJob::Clear : field::FairyJob::Hunt;
                    (void)village->controller.AssignJob(fairies[idx].id, next_job, 0u, &Bus());
                    village->fairy_cursor = (idx + 1u) % fairies.size();
                    PlaySfxCue(sfx::kConfirm);
                }
            } else if (h == ::core::Fnv1a64Str("fairy-expedition")) {
                const auto fairies = village->controller.Fairies();
                if (!fairies.empty()) {
                    (void)village->controller.LaunchExpedition(fairies.front().id, field::ExpeditionTier::Daytrip);
                    PlaySfxCue(sfx::kConfirm);
                }
            } else if (h == ::core::Fnv1a64Str("fairy-exit")) {
                pressed |= sdk::kInputCancel;
            }
        }
        return;
    }

    if (action.screen_id == kWorldMap) {
        if (auto* wm = std::get_if<WorldMapScene>(&m_scene)) {
            if (h == ::core::Fnv1a64Str("world-enter-node") && action.value_i64 >= 0 &&
                static_cast<usize>(action.value_i64) < wm->controller.Nodes().size()) {
                const auto& node = wm->controller.Nodes()[static_cast<usize>(action.value_i64)];
                PlaySfxCue(sfx::kConfirm);
                if (node.is_fairy_village) {
                    EnterFairyVillage(field::CommuZone::VillageHub, &m_catalog_view);
                } else if (node.fishing_spot > 0u) {
                    (void)EnterFishing(node.fishing_spot - 1u, &m_catalog_view);
                } else {
                    EnterField(node.area_id, std::format("area{:03}", node.area_id));
                }
            } else if (h == ::core::Fnv1a64Str("world-enter-nearest")) {
                pressed |= sdk::kInputConfirm;
            } else if (h == ::core::Fnv1a64Str("world-open-camp")) {
                pressed |= sdk::kInputMenu;
            } else if (h == ::core::Fnv1a64Str("world-toggle-ship")) {
                (void)wm->controller.TryToggleShip(true, false);
                PlaySfxCue(sfx::kConfirm);
            } else if (h == ::core::Fnv1a64Str("world-toggle-guide")) {
                pressed |= sdk::kInputCancel;
            }
        }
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
        HandleUiAction(action, pressed);
    }
    if (m_ui_settings_overlay_open && (pressed & sdk::kInputCancel) != 0u) {
        m_ui_settings_overlay_open = false;
        pressed &= ~sdk::kInputCancel;
        PlaySfxCue(sfx::kCancel);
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
