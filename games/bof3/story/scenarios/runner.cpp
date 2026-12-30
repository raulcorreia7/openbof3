// [bof3:story.scenario_runner] Data-driven scenario beat engine, ending credits, and NG+ carryover.
// Source: bof3-decomp src/overlays/scenario/scena00/00/ .. scena19/00/

#include <bof3/story/scenarios/scenario.hpp>

#include <array>

namespace bof3::story {
namespace {

constexpr i32 kEffectOtZFront = 12;
constexpr i32 kEffectOtZMid = 24;
constexpr u32 kEffectLayerFront = 3u;
constexpr u32 kEffectLayerUi = 4u;
constexpr u8 kBrightColor = 0xE0u;
constexpr f32 kCreditsOriginX = 16.0f;
constexpr f32 kCreditsBarWidth = 288.0f;
constexpr f32 kCreditsGlyphSize = 16.0f;
constexpr u8 kCreditsBarShade = 0xD8u;
constexpr u8 kPackedTriggerStride = 5u;
constexpr u8 kPackedVerticalBit = 0x80u;
constexpr u8 kPackedFacingMask = 0x0Fu;

// Retail 5-byte packed cell trigger tables extracted from SCENA00..SCENA12 overlays:
// {area_id, cell_x, cell_y, (vertical_bit | required_facing), span_len}.
constexpr std::array<u8, 15u> kScena00PackedBytes{{
    0x18u,
    0x63u,
    0x13u,
    0x88u,
    0x03u, // area024 DaunaMineWhelp crystal/Gary-Mogu x=99, y=19..21 (spawn is 99,17)
    0x18u,
    0x14u,
    0x0Cu,
    0x88u,
    0x10u, // area024 DaunaMineWhelp exit walkway x=20, y=12..27
    0x02u,
    0x2Bu,
    0x3Eu,
    0x88u,
    0x0Cu, // area002 DaunaMineWorker shaft x=43, y=62..73
}};
constexpr std::array<ScenarioPackedTriggerBinding, 3u> kScena00PackedBindings{{
    {.step = 2u, .unless_flag = StoryFlag::GaryMoguDefeated},
    {.step = 3u, .required_flag = StoryFlag::GaryMoguDefeated, .unless_flag = StoryFlag::MineEscaped},
    {.step = 3u, .unless_flag = StoryFlag::MineEscaped},
}};
constexpr ScenarioPackedTriggerTable kScena00PackedTable{kScena00PackedBytes, kScena00PackedBindings};

constexpr std::array<u8, 10u> kScena01PackedBytes{{
    0x08u,
    0x32u,
    0x16u,
    0x07u,
    0x02u, // area008 CedarWoodsBunyanBeforeNue x=50..51, y=22, facing=7
    0x03u,
    0x32u,
    0x16u,
    0x07u,
    0x02u, // area003 CedarWoodsBunyan x=50..51, y=22, facing=7
}};
constexpr std::array<ScenarioPackedTriggerBinding, 2u> kScena01PackedBindings{{
    {.step = 5u, .unless_flag = kStoryFlagExt.cedar_bunyan_plate_delivered},
    {.step = 5u, .unless_flag = kStoryFlagExt.cedar_bunyan_plate_delivered},
}};
constexpr ScenarioPackedTriggerTable kScena01PackedTable{kScena01PackedBytes, kScena01PackedBindings};

constexpr std::array<u8, 5u> kScena03PackedBytes{{
    0x63u,
    0x23u,
    0x4Fu,
    0x01u,
    0x01u, // area099 MountBoumoreFirst x=35, y=79, facing=1
}};
constexpr std::array<ScenarioPackedTriggerBinding, 1u> kScena03PackedBindings{{
    {.step = 4u, .unless_flag = StoryFlag::BoumoreCrossed},
}};
constexpr ScenarioPackedTriggerTable kScena03PackedTable{kScena03PackedBytes, kScena03PackedBindings};

constexpr std::array<u8, 5u> kScena04PackedBytes{{
    0x30u,
    0x83u,
    0x06u,
    0x05u,
    0x02u, // area048 MomoTowerTop x=131..132, y=6, facing=5
}};
constexpr std::array<ScenarioPackedTriggerBinding, 1u> kScena04PackedBindings{{
    {.step = 2u, .unless_flag = StoryFlag::RocketLaunched},
}};
constexpr ScenarioPackedTriggerTable kScena04PackedTable{kScena04PackedBytes, kScena04PackedBindings};

constexpr std::array<u8, 10u> kScena05PackedBytes{{
    0x34u,
    0x84u,
    0x10u,
    0x07u,
    0x02u, // area052 Dump lever x=132..133, y=16, facing=7
    0x34u,
    0x84u,
    0x13u,
    0x07u,
    0x02u, // area052 Dump gate x=132..133, y=19, facing=7
}};
constexpr std::array<ScenarioPackedTriggerBinding, 2u> kScena05PackedBindings{{
    {.step = 1u, .unless_flag = StoryFlag::PrelimsCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::PrelimsCleared, .require_interact = true},
}};
constexpr ScenarioPackedTriggerTable kScena05PackedTable{kScena05PackedBytes, kScena05PackedBindings};

constexpr std::array<u8, 20u> kScena06PackedBytes{{
    0x4Du, 0x5Du, 0x34u, 0x01u, 0x02u, // area077 LighthouseInside Flame Chrysm check
    0x4Du, 0x5Eu, 0x34u, 0x01u, 0x02u, // area077 LighthouseInside console right
    0x4Du, 0x5Du, 0x2Eu, 0x01u, 0x02u, // area077 LighthouseInside generator
    0x4Du, 0x74u, 0x06u, 0x01u, 0x02u, // area077 LighthouseInside beacon summit
}};
constexpr std::array<ScenarioPackedTriggerBinding, 4u> kScena06PackedBindings{{
    {.step = 2u, .unless_flag = StoryFlag::BeaconLit, .require_interact = true},
    {.step = 2u, .unless_flag = StoryFlag::BeaconLit, .require_interact = true},
    {.step = 2u, .unless_flag = StoryFlag::BeaconLit, .require_interact = true},
    {.step = 3u, .unless_flag = StoryFlag::GazerDefeated},
}};
constexpr ScenarioPackedTriggerTable kScena06PackedTable{kScena06PackedBytes, kScena06PackedBindings};

constexpr std::array<u8, 5u> kScena07PackedBytes{{
    0x55u,
    0x25u,
    0x3Du,
    0x01u,
    0x02u, // area085 AngelTowerGarrFight x=37..38, y=61, facing=1
}};
constexpr std::array<ScenarioPackedTriggerBinding, 1u> kScena07PackedBindings{{
    {.step = 4u, .unless_flag = StoryFlag::ChildhoodComplete},
}};
constexpr ScenarioPackedTriggerTable kScena07PackedTable{kScena07PackedBytes, kScena07PackedBindings};

constexpr std::array<u8, 70u> kScena09PackedBytes{{
    0x75u, 0x55u, 0x2Eu, 0x07u, 0x01u, // area117 HiddenFactoryEntrance console 1
    0x75u, 0x55u, 0x2Bu, 0x07u, 0x01u, // area117 HiddenFactoryEntrance console 2
    0x75u, 0x52u, 0x30u, 0x07u, 0x01u, // area117 HiddenFactoryEntrance console 3
    0x75u, 0x52u, 0x29u, 0x07u, 0x01u, // area117 HiddenFactoryEntrance console 4
    0x76u, 0x41u, 0x12u, 0x07u, 0x01u, // area118 HiddenFactoryRooms upper door
    0x76u, 0x3Cu, 0x0Du, 0x07u, 0x01u, // area118 HiddenFactoryRooms lower door
    0x77u, 0x4Fu, 0x43u, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug terminal 1
    0x77u, 0x4Fu, 0x3Fu, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug terminal 2
    0x77u, 0x4Fu, 0x3Bu, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug terminal 3
    0x77u, 0x3Cu, 0x46u, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug terminal 4
    0x77u, 0x3Cu, 0x44u, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug terminal 5
    0x77u, 0x48u, 0x4Cu, 0x07u, 0x01u, // area119 HiddenFactoryHugeSlug power switch
    0x77u, 0x0Du, 0x0Cu, 0x05u, 0x01u, // area119 HiddenFactoryHugeSlug factory exit / boss
    0x27u, 0x58u, 0x0Du, 0x01u, 0x02u, // area039 WyndiaCastle Rei lock
}};
constexpr std::array<ScenarioPackedTriggerBinding, 14u> kScena09PackedBindings{{
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared, .require_interact = true},
    {.step = 1u, .unless_flag = StoryFlag::HiddenFactoryCleared},
    {.step = 2u, .unless_flag = StoryFlag::YggdrasilCommuneDone, .require_interact = true},
}};
constexpr ScenarioPackedTriggerTable kScena09PackedTable{kScena09PackedBytes, kScena09PackedBindings};

constexpr std::array<u8, 20u> kScena12PackedBytes{{
    0x88u, 0x09u, 0x59u, 0x87u, 0x02u, // area136 BlackShipBoost console 1
    0x88u, 0x09u, 0x5Au, 0x87u, 0x02u, // area136 BlackShipBoost console 2
    0x88u, 0x09u, 0x5Bu, 0x87u, 0x02u, // area136 BlackShipBoost console 3
    0xBCu, 0x0Fu, 0x3Bu, 0x01u, 0x02u, // area188 BlackShip hull switch
}};
constexpr std::array<ScenarioPackedTriggerBinding, 4u> kScena12PackedBindings{{
    {.step = 1u, .unless_flag = StoryFlag::BlackShipBoostCleared},
    {.step = 1u, .unless_flag = StoryFlag::BlackShipBoostCleared},
    {.step = 1u, .unless_flag = StoryFlag::BlackShipBoostCleared},
    {.step = 3u, .unless_flag = kStoryFlagExt.black_ship_switch_toggled},
}};
constexpr ScenarioPackedTriggerTable kScena12PackedTable{kScena12PackedBytes, kScena12PackedBindings};

[[nodiscard]] bool MatchFacing(u8 leader_facing, u8 required_facing, u8 facing_mask) noexcept {
    if (required_facing != kTriggerFacingAny && leader_facing != required_facing) return false;
    if (facing_mask != 0u && ((facing_mask & static_cast<u8>(1u << (leader_facing & 7u))) == 0u)) return false;
    return true;
}

[[nodiscard]] bool MatchBeatPreconditions(const ScenarioHost& host, const ScenarioBeatSpec& beat, Cell pos) noexcept {
    const bool area_match = host.state.area_id == Id(beat.trigger_area) ||
                            (beat.alt_trigger_area != Area::None && host.state.area_id == Id(beat.alt_trigger_area));
    if (!area_match) return false;
    const u16 max_x = static_cast<u16>(beat.trigger.x + (beat.trigger_w > 0u ? beat.trigger_w - 1u : 0u));
    const u16 max_y = static_cast<u16>(beat.trigger.y + (beat.trigger_h > 0u ? beat.trigger_h - 1u : 0u));
    if (pos.x < beat.trigger.x || pos.x > max_x || pos.y < beat.trigger.y || pos.y > max_y) return false;
    if (!MatchFacing(host.leader_facing, beat.required_facing, 0u)) return false;
    if (beat.required_npc_id != 0u && (!host.interact_pressed || host.active_npc_id != beat.required_npc_id)) {
        return false;
    }
    if (beat.required_flag != StoryFlag::None && !host.HasFlag(beat.required_flag)) return false;
    if (beat.completion_flag != StoryFlag::None && host.HasFlag(beat.completion_flag)) return false;
    if (beat.required_item_id != 0u && beat.required_item_count > 0u &&
        host.ItemCount(beat.required_item_cat, beat.required_item_id) < beat.required_item_count) {
        return false;
    }
    return true;
}

void StartBeatEffects(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.bgm_on_enter != Bgm::None) {
        host.PlayBgm(beat.bgm_on_enter);
    }
    if (beat.palette_id != 0u) {
        host.PaintCell(beat.trigger_area, beat.trigger, beat.palette_id);
    }
    if (beat.scene_effect_kind != 0u) {
        const auto kind = static_cast<SceneEffectKind>(beat.scene_effect_kind);
        host.StartSceneEffect(kind, static_cast<f32>(beat.trigger.x), static_cast<f32>(beat.trigger.y));
        StepPersistentSceneEffects(host.effects, host.state.script_vars[0], host.prim_emitter);
    }
    if (beat.sfx != Sfx::None) {
        host.PlaySfx(beat.sfx);
    }
    if (beat.sfx_raw_id != 0u) {
        host.PlaySfx(beat.sfx_raw_id);
    }
    if (beat.shake_camera) {
        host.ShakeCamera();
    }
    if (beat.message_id != 0u) {
        host.ShowMessage(beat.trigger_area, beat.message_id);
    }
    if (beat.battle != Encounter::None) {
        host.StartBattle(beat.trigger_area, beat.battle);
    }
}

void CompleteBeat(ScenarioHost& host, const ScenarioBeatSpec& beat) {
    if (beat.reward_item_id != 0u && beat.reward_item_count > 0u) {
        host.GiveItem(beat.reward_item_cat, beat.reward_item_id, beat.reward_item_count);
    }
    if (beat.completion_flag != StoryFlag::None) {
        host.Flag(beat.completion_flag);
    }
    if (beat.secondary_flag != StoryFlag::None) {
        host.Flag(beat.secondary_flag);
    }
    if (beat.party_preset != PartyPreset::None) {
        (void)host.SetupPartyOrClear(beat.party_preset);
    }
    if (beat.bgm_on_complete != Bgm::None) {
        host.PlayBgm(beat.bgm_on_complete);
    }
    if (beat.fade_out) {
        host.FadeOut();
    }
    if (beat.xa_id != 0u) {
        host.PlayVoice(beat.xa_id);
    }
    if (beat.warp_area != Area::None) {
        host.WarpTo(beat.warp_area, beat.warp);
    }
    if (beat.advance_to != Chapter::None) {
        host.AdvanceTo(beat.advance_to);
    }
    host.FinishStep();
}

} // namespace

i32 ScenarioHost::ProbeTriggerRects(Cell pos, std::span<const ScenarioTriggerRect> rects) noexcept {
    for (const auto& rect : rects) {
        const bool area_match =
            state.area_id == Id(rect.area) || (rect.alt_area != Area::None && state.area_id == Id(rect.alt_area));
        if (!area_match) continue;
        if (pos.x < rect.x_min || pos.x > rect.x_max || pos.y < rect.y_min || pos.y > rect.y_max) continue;
        if (!MatchFacing(leader_facing, rect.required_facing, rect.facing_mask)) continue;
        if (rect.require_interact && !interact_pressed) continue;
        if (rect.required_npc_id != 0u && (!interact_pressed || active_npc_id != rect.required_npc_id)) continue;
        if (rect.required_flag != StoryFlag::None && !HasFlag(rect.required_flag)) continue;
        if (rect.unless_flag != StoryFlag::None && HasFlag(rect.unless_flag)) continue;
        if (rect.required_leader_id != kAnyCharId && leader_char_id != rect.required_leader_id) continue;
        if (rect.required_party_member_id != kAnyCharId && !HasPartyMember(rect.required_party_member_id)) continue;
        if (rect.required_item_id != 0u &&
            ItemCount(rect.required_item_cat, static_cast<u16>(rect.required_item_id)) < rect.required_item_count) {
            continue;
        }
        EnterStep(rect.step, rect.sub_step);
        return rect.result;
    }
    return -1;
}

i32 ScenarioHost::ProbeRetailPackedTriggers(std::span<const u8> packed_table, usize count, Cell pos,
                                            u8 facing) const noexcept {
    const auto cell_x = static_cast<u8>(pos.x & 0xFFu);
    const auto cell_y = static_cast<u8>(pos.y & 0xFFu);
    const auto area_key = static_cast<u8>(state.area_id & 0xFFu);
    for (usize i = 0u; i < count; ++i) {
        const usize base = i * kPackedTriggerStride;
        if (base + kPackedTriggerStride > packed_table.size()) break;
        const u8 entry_area = packed_table[base];
        if (entry_area != area_key) continue;
        const u8 entry_x = packed_table[base + 1u];
        const u8 entry_y = packed_table[base + 2u];
        const u8 entry_flags = packed_table[base + 3u];
        const u8 span_len = packed_table[base + 4u];
        for (i32 j = static_cast<i32>(span_len) - 1; j >= 0; --j) {
            const bool matched = (entry_flags & kPackedVerticalBit) != 0u
                                     ? (cell_x == entry_x && cell_y == static_cast<u8>(entry_y + j))
                                     : (cell_x == static_cast<u8>(entry_x + j) && cell_y == entry_y);
            if (!matched) continue;
            const u8 req = static_cast<u8>(entry_flags & kPackedFacingMask);
            if (req == kTriggerFacingAny || req == facing) {
                return static_cast<i32>(i);
            }
            break;
        }
    }
    return -1;
}

const ScenarioPackedTriggerTable* FindRetailPackedTriggers(u32 scenario_id) noexcept {
    switch (scenario_id) {
    case Id(Chapter::DaunaMine):
        return &kScena00PackedTable;
    case Id(Chapter::CedarWoods):
        return &kScena01PackedTable;
    case Id(Chapter::Wyndia):
        return &kScena03PackedTable;
    case Id(Chapter::MomoTower):
        return &kScena04PackedTable;
    case Id(Chapter::Contest):
        return &kScena05PackedTable;
    case Id(Chapter::Rhapala):
        return &kScena06PackedTable;
    case Id(Chapter::AngelTower):
        return &kScena07PackedTable;
    case Id(Chapter::HiddenFactory):
        return &kScena09PackedTable;
    case Id(Chapter::BlackShip):
        return &kScena12PackedTable;
    default:
        return nullptr;
    }
}

void InitChapter(ScenarioHost& host, Chapter chapter, Bgm bgm, PartyPreset party) {
    host.state.scenario_id = static_cast<u8>(Id(chapter));
    host.state.step = 0u;
    host.state.sub_step = 0u;
    host.state.timer = 0u;
    host.state.script_vars.fill(0u);
    host.state.script_active = false;
    host.effects.Clear();
    if (party != PartyPreset::None) {
        host.SetParty(party);
    }
    host.PlayBgm(bgm);
}

void InitScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table) {
    InitChapter(host, table.chapter, table.bgm, table.initial_party);
}

void DispatchScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u8 step) {
    for (const auto& beat : table.beats) {
        if (beat.step != step) continue;
        if (host.state.sub_step == 0u) {
            StartBeatEffects(host, beat);
            host.state.sub_step = 1u;
            if (beat.battle == Encounter::None && beat.message_id == 0u) {
                CompleteBeat(host, beat);
            }
        } else {
            const bool waiting = (beat.battle != Encounter::None && host.state.battle_busy) ||
                                 (beat.message_id != 0u && host.state.message_busy);
            if (!waiting) {
                CompleteBeat(host, beat);
            }
        }
        return;
    }
}

i32 ProbeScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table, u16 x, u16 y) {
    const Cell pos{x, y};
    for (usize i = 0u; i < table.beats.size(); ++i) {
        const auto& beat = table.beats[i];
        if (MatchBeatPreconditions(host, beat, pos)) {
            host.EnterStep(beat.step, beat.start_sub_step);
            return static_cast<i32>(i);
        }
    }
    return -1;
}

void FrameScenarioTable(ScenarioHost& host, const ScenarioTableSpec& table) {
    ++host.state.frame_count;
    if (host.state.step != 0u) {
        DispatchScenarioTable(host, table, host.state.step);
    }
}

void ScenarioProgram::Init(ScenarioHost& host) const {
    host.program = this;
    if (on_init != nullptr) {
        on_init(host);
        return;
    }
    InitChapter(host, static_cast<Chapter>(scenario_id), initial_bgm, initial_party);
}

void ScenarioProgram::Tick(ScenarioHost& host) const {
    host.program = this;
    if (on_frame != nullptr) {
        on_frame(host);
        return;
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    FrameScenarioTable(host, table);
}

i32 ScenarioProgram::Probe(ScenarioHost& host, u16 x, u16 y) const {
    host.program = this;
    if (probe_position != nullptr) {
        return probe_position(host, x, y);
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    return ProbeScenarioTable(host, table, x, y);
}

void ScenarioProgram::Dispatch(ScenarioHost& host, u8 step) const {
    host.program = this;
    if (dispatch_state != nullptr) {
        dispatch_state(host, step);
        return;
    }
    const ScenarioTableSpec table{static_cast<Chapter>(scenario_id), initial_bgm, initial_party, beats};
    DispatchScenarioTable(host, table, step);
}

void EmitScenarioEffectQuad(PsxPrimEmitter* emitter, const ScenarioEffectQuad& spec) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxQuadVertexCount> quad{{
        {.position = {spec.x0, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
        {.position = {spec.x0 + spec.w, spec.y0 + spec.h, 0.0f}, .r = spec.r, .g = spec.g, .b = spec.b},
    }};
    emitter->EmitPolyG4(quad, kEffectOtZFront, kEffectLayerFront, true, spec.abr, true);
}

void EmitScenarioSparkTri(PsxPrimEmitter* emitter, f32 cx, f32 cy, f32 radius) {
    if (emitter == nullptr) return;
    const std::array<PsxVertex, kPsxTriVertexCount> tri{{
        {.position = {cx, cy - radius, 0.0f}, .r = kBrightColor, .g = kBrightColor, .b = kPsxGouraudNeutral},
        {.position = {cx + radius, cy + radius, 0.0f}, .r = kPsxGouraudNeutral, .g = kBrightColor, .b = kBrightColor},
        {.position = {cx - radius, cy + radius, 0.0f}, .r = kBrightColor, .g = kPsxGouraudNeutral, .b = kBrightColor},
    }};
    emitter->EmitPolyG3(tri, kEffectOtZMid, kEffectLayerFront, true, PsxAbrMode::Additive, true);
}

bool StepEndingCredits(EndingCreditsState& credits, PsxPrimEmitter* emitter) {
    if (credits.finished) return true;
    ++credits.frames_elapsed;
    if (emitter != nullptr) {
        for (u32 row = 0u; row < kCreditsLayout.visible_rows; ++row) {
            if (credits.line_index + row < credits.total_lines) {
                const f32 y =
                    static_cast<f32>(row * kCreditsLayout.line_height_px) - static_cast<f32>(credits.scroll_px);
                const std::array<PsxVertex, kPsxQuadVertexCount> strip{{
                    {.position = {kCreditsOriginX, y, 0.0f},
                     .r = kCreditsBarShade,
                     .g = kCreditsBarShade,
                     .b = kCreditsBarShade},
                    {.position = {kCreditsOriginX + kCreditsBarWidth, y, 0.0f},
                     .r = kCreditsBarShade,
                     .g = kCreditsBarShade,
                     .b = kCreditsBarShade},
                    {.position = {kCreditsOriginX, y + kCreditsGlyphSize, 0.0f},
                     .r = kCreditsBarShade,
                     .g = kCreditsBarShade,
                     .b = kCreditsBarShade},
                    {.position = {kCreditsOriginX + kCreditsBarWidth, y + kCreditsGlyphSize, 0.0f},
                     .r = kCreditsBarShade,
                     .g = kCreditsBarShade,
                     .b = kCreditsBarShade},
                }};
                emitter->EmitPolyG4(strip, kEffectOtZFront, kEffectLayerUi, true, PsxAbrMode::HalfAlpha, true);
            }
        }
    }
    if (credits.line_index >= credits.total_lines) {
        credits.finished = true;
        return true;
    }
    if (++credits.scroll_px >= kCreditsLayout.line_height_px) {
        credits.scroll_px = 0u;
        if (++credits.line_index >= credits.total_lines) {
            credits.finished = true;
            return true;
        }
    }
    return false;
}

NewGamePlusResult BuildNewGamePlusCarryover(ScenarioHost& host, const NewGamePlusCarryover& carryover) {
    NewGamePlusResult result{};
    result.start_scenario_id = Id(Chapter::DaunaMine);
    result.start_area_id = Id(Area::DaunaMineEntrance);
    result.clear_count = carryover.clear_count + 1u;
    result.zenny = carryover.carry_zenny ? carryover.zenny : 0u;
    result.unlocked_gene_mask = carryover.carry_genes ? carryover.unlocked_gene_mask : 0u;
    result.unlocked_master_mask = carryover.carry_masters ? carryover.unlocked_master_mask : 0u;
    result.clear_flag_set = true;

    host.Flag(StoryFlag::ClearSaveComplete).Flag(StoryFlag::NewGamePlusArmed);

    constexpr std::array<StoryFlag, 9u> kStoryResetFlags{{
        StoryFlag::AdultZombieDragonCleared,
        StoryFlag::AdultReiReunited,
        StoryFlag::AdultGarrTempleCleared,
        StoryFlag::HiddenFactoryCleared,
        StoryFlag::GaistDefeated,
        StoryFlag::ShisuDishServed,
        StoryFlag::AmmoniteDefeated,
        StoryFlag::DesertCrossed,
        StoryFlag::MyriaFinalDefeated,
    }};
    for (u32 f = kClearSave.reset_flag_first; f < kClearSave.reset_flag_end; ++f) {
        host.SetFlag(f, false);
        result.cleared_flags.push_back(f);
    }
    for (const StoryFlag flag : kStoryResetFlags) {
        host.Flag(flag, false);
        result.cleared_flags.push_back(Id(flag));
    }
    host.WarpTo(kLocations.dauna_mine_entrance).AdvanceTo(Chapter::DaunaMine);
    return result;
}

ScenarioHost& ScenarioHost::SetFlag(u32 flag_id, bool value) {
    bool updated = false;
    for (auto& [k, v] : flags) {
        if (k == flag_id) {
            v = value;
            updated = true;
            break;
        }
    }
    if (!updated) flags.emplace_back(flag_id, value);
    return Emit(ScenarioAction::Flag(flag_id, value));
}

bool ScenarioHost::TestFlag(u32 flag_id) const noexcept {
    for (const auto& [k, v] : flags) {
        if (k == flag_id) return v;
    }
    return false;
}

ScenarioHost& ScenarioHost::SetItemCount(u16 category, u16 item_id, u32 count) {
    for (auto& entry : items) {
        if (entry.category == category && entry.item_id == item_id) {
            entry.count = count;
            return *this;
        }
    }
    items.push_back({.category = category, .item_id = item_id, .count = count});
    return *this;
}

u32 ScenarioHost::ItemCount(u16 category, u16 item_id) const noexcept {
    for (const auto& entry : items) {
        if (entry.category == category && entry.item_id == item_id) return entry.count;
    }
    return 0u;
}

ScenarioHost& ScenarioHost::GiveItem(u16 category, u16 item_id, u32 count) {
    SetItemCount(category, item_id, ItemCount(category, item_id) + count);
    return Emit(ScenarioAction::GiveItem(category, item_id, count));
}

bool ScenarioHost::HasPartyMember(u32 char_id) const noexcept {
    if (leader_char_id == char_id && !party_char_ids.empty()) return true;
    for (const u32 member : party_char_ids) {
        if (member == char_id) return true;
    }
    return false;
}

bool ScenarioHost::SetupPartyOrRecover(PartyPreset preset, u8 recovery_var0) {
    SetParty(preset);
    if (party_setup_failed) {
        state.script_vars[0] = recovery_var0;
        party_setup_failed = false;
        return false;
    }
    return true;
}

bool ScenarioHost::SetupPartyOrClear(PartyPreset preset) {
    SetParty(preset);
    if (party_setup_failed) {
        party_setup_failed = false;
        FinishStep();
        return false;
    }
    return true;
}

ScenarioHost& ScenarioHost::StartSceneEffect(SceneEffectKind kind, f32 cx, f32 cy) {
    StartPersistentSceneEffect(effects, kind, cx, cy);
    return Emit(ScenarioAction::StartEffect(static_cast<u8>(kind), static_cast<u32>(cx), static_cast<u32>(cy)));
}

ScenarioHost& ScenarioHost::StopSceneEffects() {
    effects.Clear();
    return Emit(ScenarioAction::StopEffects());
}

ScenarioHost& ScenarioHost::PaintCell(Area area, Cell cell, u16 palette_id) {
    if (prim_emitter != nullptr) {
        prim_emitter->CellSetPalette(cell.x, cell.y, palette_id);
    }
    return Emit(ScenarioAction::CellPalette(area, cell, palette_id));
}

ScenarioHost& ScenarioHost::EnterStep(u8 step, u8 sub_step) noexcept {
    state.step = step;
    state.sub_step = sub_step;
    state.script_active = true;
    return *this;
}

ScenarioHost& ScenarioHost::FinishStep() noexcept {
    state.script_active = false;
    state.step = 0u;
    state.sub_step = 0u;
    return *this;
}

bool ScenarioHost::RunBattleStep(Area area, Encounter encounter, StoryFlag on_clear) {
    if (state.sub_step == 0u) {
        StartBattle(area, encounter);
        state.sub_step = 1u;
        return false;
    }
    if (state.battle_busy) return false;
    if (on_clear != StoryFlag::None) Flag(on_clear);
    FinishStep();
    return true;
}

bool ScenarioHost::RunMessageStep(Area area, u32 message_id, StoryFlag on_clear) {
    if (state.sub_step == 0u) {
        ShowMessage(area, message_id);
        state.sub_step = 1u;
        return false;
    }
    if (state.message_busy) return false;
    if (on_clear != StoryFlag::None) Flag(on_clear);
    FinishStep();
    return true;
}

i32 ScenarioHost::ProbeTriggers(Cell pos, std::span<const ScenarioTrigger> triggers) noexcept {
    for (const auto& trig : triggers) {
        const bool area_match =
            state.area_id == Id(trig.area) || (trig.alt_area != Area::None && state.area_id == Id(trig.alt_area));
        if (!area_match || pos != trig.cell) continue;
        if (trig.unless_flag != StoryFlag::None && HasFlag(trig.unless_flag)) continue;
        EnterStep(trig.step);
        return trig.result;
    }
    return -1;
}

void RegisterAllScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry) {
    RegisterAct1ScenarioPrograms(registry);
    RegisterChildhoodScenarios(registry);
    RegisterAdultScenarios(registry);
}

} // namespace bof3::story
