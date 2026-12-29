#pragma once

// Story program registries, script hosts, catalogs, and SPU synth sub-host owned by SceneHost.

#include <bof3/render/audio/spu_synth.hpp>
#include <bof3/story/areas/area.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/encounters/characters.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/scenarios/scenario.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/party/dragon.hpp>
#include <bof3/systems/party/masters.hpp>
#include <bof3/systems/script/actor_script_vm.hpp>
#include <engine/sim/luau_host.hpp>

#include <memory>

namespace bof3::scene {

struct SceneStoryAudioSubHost {
    sim::PrototypeDb live_catalog{};
    bof3::core::StableIdRegistry stable_ids{};
    std::unique_ptr<sim::LuauHost> luau_host{};
    bof3::party::MasterRoster masters{};
    bof3::party::DragonCatalog dragons{};
    story::ProgramRegistry<story::ScenarioProgram> scenarios{};
    story::ProgramRegistry<story::AreaProgram> areas{};
    story::ProgramRegistry<story::spells::SpellProgram> bmagic{};
    story::ProgramRegistry<story::boss::BossEncounter> bosses{};
    story::ProgramRegistry<story::FieldPartyPreset> plchars{};
    story::ScenarioHost scenario_host{};
    story::AreaScriptContext area_ctx{};
    script::ActorScriptHost actor_script_host{};
    audio::SPUSynth spu_synth{};
};

} // namespace bof3::scene
