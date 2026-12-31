#include <bof3/view/modern_game_session.hpp>

#include <algorithm>
#include <cstring>

namespace bof3::view {

namespace {

void HashU64(::core::SHA256Hasher& h, u64 value) noexcept {
    ::core::byte buf[8u]{};
    std::memcpy(buf, &value, sizeof(buf));
    h.Update(::core::Span<const ::core::byte>{buf, sizeof(buf)});
}

void HashI64(::core::SHA256Hasher& h, i64 value) noexcept {
    HashU64(h, static_cast<u64>(value));
}

void HashStr(::core::SHA256Hasher& h, StrView sv) noexcept {
    HashU64(h, static_cast<u64>(sv.size()));
    if (!sv.empty()) {
        h.Update(::core::Span<const ::core::byte>{reinterpret_cast<const ::core::byte*>(sv.data()), sv.size()});
    }
}

} // namespace

ModernGameSession::ModernGameSession(EnhancementPolicy policy, u32 rng_seed)
    : m_policy(policy), m_runtime(), m_luau(m_runtime),
      m_rules(&m_runtime.Rules(), sim_rules::RuleLimits::UnlockedModern()),
      m_party(sim_party::PartyLimits::UnlockedModern()), m_battle(sim_rules::RuleLimits::UnlockedModern(), &m_catalog,
                                                                  &m_runtime.Rules(), &m_runtime.EventsBus(), &m_luau),
      m_fishing(&m_catalog, sim_rules::RuleLimits::UnlockedModern(), &m_runtime.EventsBus()),
      m_fairy_village(&m_catalog, sim_rules::RuleLimits::UnlockedModern(), &m_runtime.Rules(), &m_runtime.EventsBus()),
      m_field(sim_field::FieldLimits::UnlockedModern()), m_rng(rng_seed) {
    BindInternalServices();
    SyncSubsystemPolicies();
}

void ModernGameSession::BindInternalServices() {
    m_dialogue.AttachCatalog(&m_i18n_catalog);
    m_battle.SetCatalog(&m_catalog);
    m_battle.SetRuleRegistry(&m_runtime.Rules());
    m_battle.SetEventBus(&m_runtime.EventsBus());

    sim_field::FieldEngineServices fsvc{};
    fsvc.catalog = &m_catalog;
    fsvc.party = &m_party;
    fsvc.world = &m_world;
    fsvc.phases = &m_phases;
    fsvc.rules = &m_rules;
    fsvc.luau = (!m_policy.IsVanilla() && m_policy.mod_hooks) ? &m_luau : nullptr;
    m_field.BindServices(fsvc);
}

void ModernGameSession::SyncSubsystemPolicies() {
    const bool classic = m_policy.IsVanilla() || !m_policy.extended_limits;
    const auto rule_limits = classic ? sim_rules::RuleLimits::Classic1to1() : sim_rules::RuleLimits::UnlockedModern();
    const auto party_limits =
        classic ? sim_party::PartyLimits::Classic1to1() : sim_party::PartyLimits::UnlockedModern();
    const auto field_limits =
        classic ? sim_field::FieldLimits::Classic1to1() : sim_field::FieldLimits::UnlockedModern();

    m_rules.SetLimits(rule_limits);
    m_party.limits = party_limits;
    m_battle.SetLimits(rule_limits);
    m_fishing.SetLimits(rule_limits);
    m_fairy_village.SetLimits(rule_limits);
    m_field.SetLimits(field_limits);

    const bool use_luau = !m_policy.IsVanilla() && m_policy.mod_hooks;
    m_battle.SetLuauHost(use_luau ? &m_luau : nullptr);
    m_dialogue.SetVanillaBypass(m_policy.IsVanilla() || !m_policy.i18n);
    BindInternalServices();
}

void ModernGameSession::SetPolicy(EnhancementPolicy policy) {
    m_policy = policy;
    SyncSubsystemPolicies();
}

void ModernGameSession::LoadCatalog(data::PrototypeCatalog catalog) {
    m_catalog = std::move(catalog);
    (void)m_catalog.RecomputeDigest();
    sim_party::SeedRosterFromCatalog(m_party, m_catalog);
    m_fishing.SyncCatalogMetadata();
    BindInternalServices();
}

void ModernGameSession::NotifyCameraCut() noexcept {
    ++m_cut_epoch;
    m_curr_actors = SceneProjector::CaptureActors(m_field, &m_battle.State(), &m_fishing.State(), m_phases.Current(),
                                                  m_tick_count, m_cut_epoch);
    m_prev_actors = m_curr_actors;
}

bool ModernGameSession::TransitionPhase(const sim_world::PhaseTransitionRequest& req) {
    const auto delta = m_phases.Execute(req);
    if (!delta.executed) return false;
    NotifyCameraCut();
    return true;
}

sim_party::ActionDelta ModernGameSession::ExecutePartyAction(sim_party::ActionPayload payload) {
    sim_party::PartyActionContext ctx{
        .state = &m_party,
        .catalog = &m_catalog,
        .rules = &m_rules,
    };
    sim_party::GameAction action{ctx, std::move(payload)};
    return action.Execute();
}

sim_field::FieldDelta ModernGameSession::ExecuteFieldAction(sim_field::FieldActionPayload payload) {
    sim_field::FieldAction action{&m_field, std::move(payload)};
    auto delta = action.Execute();
    for (const auto& cue : delta.events.audio_cues) {
        m_pending_field_audio.push_back(cue);
    }
    return delta;
}

void ModernGameSession::Step(const SessionInput& input) {
    const auto active_phase = m_phases.Current();
    if (m_tick_count == 0u && m_curr_actors.actors.empty()) {
        m_curr_actors = SceneProjector::CaptureActors(m_field, &m_battle.State(), &m_fishing.State(), active_phase,
                                                      m_tick_count, m_cut_epoch);
    }
    m_prev_actors = m_curr_actors;
    m_pending_field_audio.clear();
    m_pending_fishing_audio.clear();

    switch (active_phase) {
    case sim_world::GamePhase::Field:
        if (input.move_active) {
            (void)ExecuteFieldAction(sim_field::WalkFieldPayload{
                .facing = input.move_facing,
                .dash = input.dash,
                .advance_full_step = true,
            });
        }
        (void)m_field.Camera().Step();
        break;
    case sim_world::GamePhase::Dialogue:
        m_dialogue.Tick(1u);
        if (input.confirm) m_dialogue.Confirm();
        break;
    case sim_world::GamePhase::Fishing: {
        sim_minigames::FishingAction fact{};
        fact.kind = sim_minigames::FishingActionKind::TickFrame;
        fact.input = input.fishing;
        auto fres = m_fishing.Execute(fact, m_rng);
        for (const auto& cue : fres.audio_cues) {
            m_pending_fishing_audio.push_back(cue);
        }
        break;
    }
    case sim_world::GamePhase::Cutscene:
        if (m_field.Sequencer().CutsceneActive()) {
            sim_field::FieldEventBatch ev{};
            (void)m_field.Sequencer().StepCutscene(m_field.Flags(), ev, &m_phases);
            for (const auto& cue : ev.audio_cues) {
                m_pending_field_audio.push_back(cue);
            }
        }
        break;
    default:
        break;
    }

    ++m_tick_count;
    m_runtime.Events().Flush();

    m_curr_actors = SceneProjector::CaptureActors(m_field, &m_battle.State(), &m_fishing.State(), m_phases.Current(),
                                                  m_tick_count, m_cut_epoch);

    if (m_attestation_hook) {
        SessionTickAttestation att{};
        att.tick = m_tick_count;
        att.phase = m_phases.Current();
        att.digest = ComputeStateDigest();
        att.field_audio_cue_count = m_pending_field_audio.size();
        att.fishing_audio_cue_count = m_pending_fishing_audio.size();
        m_attestation_hook(att, *this);
    }
}

f64 ModernGameSession::AdvanceTime(f64 frame_dt_sec, const SessionInput& input) {
    const f64 clamped = std::clamp(frame_dt_sec, 0.0, kMaxFrameAccumulatorSeconds);
    m_accumulator_sec += clamped;
    while (m_accumulator_sec >= kFixedTickSecondsF64) {
        Step(input);
        m_accumulator_sec -= kFixedTickSecondsF64;
    }
    return std::clamp(m_accumulator_sec / kFixedTickSecondsF64, 0.0, 1.0);
}

ModernRenderFrame ModernGameSession::Render(f64 alpha, u32 viewport_width, u32 viewport_height) const {
    ModernRenderFrame frame{};
    const auto active_phase = m_phases.Current();

    SceneProjectionInput sin{};
    sin.phase = active_phase;
    sin.catalog = &m_catalog;
    sin.field = &m_field;
    sin.battle = &m_battle.State();
    sin.fishing = &m_fishing.State();
    sin.sprite_extensions = &m_sprite_extensions;
    sin.prev_snapshot = &m_prev_actors;
    sin.curr_snapshot = &m_curr_actors;
    sin.chrysm_props = m_chrysm_props;
    sin.dragon_gene_props = m_dragon_gene_props;
    sin.alpha = alpha;
    sin.anim_time_sec = static_cast<f64>(m_tick_count) * kFixedTickSecondsF64 + alpha * kFixedTickSecondsF64;
    sin.viewport_width = viewport_width;
    sin.viewport_height = viewport_height;
    sin.time_of_day = m_time_of_day;
    sin.interior = m_interior;

    frame.scene = m_scene_projector.Project(sin, m_policy);
    frame.shadows = m_shadow_projector.Project(frame.scene, active_phase, m_policy);
    frame.audio =
        m_audio_ui_projector.ProjectAudio(m_pending_field_audio, m_pending_fishing_audio, active_phase, m_policy);

    UiProjectionInput uin{};
    uin.tick = m_tick_count;
    uin.viewport_width = viewport_width;
    uin.viewport_height = viewport_height;
    uin.catalog = &m_catalog;
    uin.i18n_catalog = &m_i18n_catalog;
    uin.phases = &m_phases;
    uin.party = &m_party;
    uin.battle = &m_battle.State();
    uin.dialogue = &m_dialogue;
    uin.world_nav = &m_world.State();
    uin.fishing = &m_fishing.State();
    uin.fairy_village = &m_fairy_village.State();
    uin.active_shop_id = m_active_shop_id;
    uin.camp_rest_blocked = m_party.TestEventFlag(sim_party::kCampRestEventFlag);

    frame.ui = m_audio_ui_projector.ProjectUi(uin, m_policy);
    return frame;
}

bool ModernGameSession::SubmitFrame(const sdk::HostServiceTable& services,
                                    const ModernRenderFrame& frame) const noexcept {
    bool ok = true;
    if (sdk::SupportsRender(&services)) {
        ok = m_scene_projector.SubmitToRender(services, frame.scene) && ok;
        ok = m_shadow_projector.SubmitToRender(services, frame.shadows) && ok;
    }
    if (sdk::SupportsAudio(&services)) {
        ok = m_audio_ui_projector.SubmitToAudio(services, frame.audio) && ok;
    }
    if (sdk::SupportsUI(&services)) {
        ok = m_audio_ui_projector.SubmitToUi(services, frame.ui) && ok;
    }
    return ok;
}

void ModernGameSession::ExportSaveImage(sim_party::SaveBlockImage& out) const {
    sim_party::PartySimulationState snapshot = m_party;
    snapshot.area_id = m_world.State().current_area_id;
    snapshot.entry_x_fixed = static_cast<u32>(m_world.State().x_fixed);
    snapshot.entry_y_fixed = static_cast<u32>(m_world.State().y_fixed);
    snapshot.entry_facing = m_world.State().facing;
    snapshot.scene_event_flags = m_world.State().flags.event_flags;
    sim_party::ProjectToSaveImage(snapshot, out);
}

::core::Expected<void, Str> ModernGameSession::ImportSaveImage(const sim_party::SaveBlockImage& image) {
    auto res = sim_party::RestoreFromSaveImage(image, m_party, &m_catalog);
    if (!res.has_value()) return res;
    m_world.State().current_area_id = m_party.area_id;
    m_world.State().x_fixed = static_cast<i32>(m_party.entry_x_fixed);
    m_world.State().y_fixed = static_cast<i32>(m_party.entry_y_fixed);
    m_world.State().facing = m_party.entry_facing;
    m_world.State().flags.event_flags = m_party.scene_event_flags;
    NotifyCameraCut();
    return {};
}

SessionTickDigest ModernGameSession::ComputeStateDigest() const {
    ::core::SHA256Hasher h{};
    HashU64(h, m_tick_count);
    HashStr(h, m_catalog.DigestHex());

    // Phase stack.
    HashU64(h, static_cast<u64>(m_phases.Depth()));
    for (const auto& entry : m_phases.Entries()) {
        HashU64(h, static_cast<u64>(entry.phase));
        HashU64(h, entry.context_id);
        HashU64(h, entry.flags);
    }

    // Party state.
    HashI64(h, m_party.zenny);
    HashU64(h, m_party.unlocked_genes_mask);
    HashU64(h, static_cast<u64>(m_party.roster.size()));
    for (const auto& c : m_party.roster) {
        HashU64(h, c.character_id);
        HashI64(h, c.level);
        HashI64(h, c.exp);
        HashI64(h, c.hp);
        HashI64(h, c.ap);
        HashU64(h, c.status);
        HashU64(h, c.master_id);
    }

    // World & Field state.
    const auto& ws = m_world.State();
    HashU64(h, ws.current_area_id);
    HashI64(h, ws.x_fixed);
    HashI64(h, ws.y_fixed);
    HashI64(h, ws.compass_heading);
    HashU64(h, static_cast<u64>(ws.travel_mode));
    HashU64(h, m_field.CurrentAreaId());
    HashU64(h, m_field.Sequencer().State().scenario_id);
    if (const auto* leader = m_field.Leader(); leader != nullptr) {
        HashI64(h, leader->x_fixed);
        HashI64(h, leader->y_fixed);
        HashI64(h, leader->z_fixed);
        HashU64(h, leader->facing);
    }

    // Battle, Fishing, Fairy Village, Dialogue state.
    const auto& bs = m_battle.State();
    HashU64(h, static_cast<u64>(bs.phase));
    HashU64(h, static_cast<u64>(bs.outcome));
    HashU64(h, bs.round);
    HashU64(h, static_cast<u64>(m_fishing.State().phase));
    HashU64(h, m_fishing.State().total_catches);
    HashU64(h, m_fairy_village.State().culture);
    HashI64(h, m_fairy_village.State().food_stock);
    HashU64(h, static_cast<u64>(m_dialogue.State().mode));
    HashStr(h, m_dialogue.State().resolved_text);

    SessionTickDigest out{};
    out.tick = m_tick_count;
    out.phase = m_phases.Current();
    out.sha256 = h.Finalize();
    out.hex = ::core::FormatSha256Hex(out.sha256);
    return out;
}

} // namespace bof3::view
