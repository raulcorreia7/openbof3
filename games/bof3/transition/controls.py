"""Project world-owned controls into private campaign builds."""

import sys
from pathlib import Path

if __name__ == "__main__":
    sys.dont_write_bytecode = True

from projection import (
    Projection,
    actor_effects,
    actor_motion,
    actor_turn,
    battle,
    battle_damage,
    battle_flow,
    battle_rewards,
    battle_selection,
    battle_turn_vitals,
    block_motion,
    damage_numbers,
    families,
    field_requests,
    menu,
    movement_step,
    pace,
    party,
    placement,
    play_clock,
    progression,
    rock_collision,
    round_end,
    route_wait,
    scenario_conditions,
    scene_frame,
    status_fade,
    turn_order,
    turn_queue,
    world,
)


def publish(path: Path, text: str) -> None:
    if not path.exists() or path.read_text() != text:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)


def install(
    decomp: str,
    revision: str,
    enhanced: str,
    host_revision: str,
    *,
    live: bool = False,
) -> None:
    # In live mode keep projected outputs isolated inside the build tree so live
    # working trees are never mutated.
    game = Path("live-decomp") if live else Path(f"decomp-{revision}")
    host = Path("live-enhanced") if live else Path(f"enhanced-{host_revision}")
    header = "src/console/bus/console.h"
    provider = Projection(enhanced, host_revision, live=live)
    console = provider.source(header)
    anchor = "struct Console\n{"
    if console.count(anchor) != 1:
        raise ValueError("unexpected console declaration")
    provider.headers("src/console/bus", "session_scene_frame.h")
    console = (
        '#include "session_scene_frame.h"\n'
        + "namespace bof3 { struct SessionControls; }\n"
        + console.replace(
            anchor,
            anchor
            + "\n    SessionSceneFrame scene{};\n    const bof3::SessionControls* controls = nullptr;",
        )
    )
    provider.files[header] = console
    for path, text in provider.files.items():
        publish(host / path, text)

    out = Projection(decomp, revision, live=live)
    menu.title(out)
    menu.fairy_report(out)
    battle.victory(out)
    menu.trade(out)
    battle.combat(out)
    world.chapter(out)
    world.ripple(out)
    world.cedar(out)
    party.field(out)
    field_requests.install(out)
    world.world_map(out)
    party.steps(out)
    battle.encounters(out)
    party.arrival(out)
    party.velocity(out)
    battle.events(out)
    # The camera loads GAME data before each consumer takes its dispatch tables.
    world.camera(out)
    play_clock.install(out)
    placement.install(out)
    scenario_conditions.install(out)
    scene_frame.install(out)
    party.actors(out)
    party.script_walk(out)
    party.actor_schedule(out)
    battle.entry(out)
    party.roster(out)
    world.contact(out)
    party.walk_cells(out)
    party.jump(out)
    party.transit(out)
    party.ladder(out)
    party.collision(out)
    party.modes(out)
    families.plchar(out)
    families.boss(out)
    families.bmagic(out)
    menu.camp_menu(out)
    world.opening(out)
    menu.configuration(out)
    # The Diary also clears input repeat on exit. Keep the transformed reset.
    menu.repeat(out)
    out.drop_resident("g_InputRepeatDelay", "g_InputRepeatButtons", "g_EncounterSteps")
    menu.save_diary(out)
    menu.labels(out)
    pace.install(out)
    movement_step.install(out)
    actor_motion.install(out)
    route_wait.install(out)
    rock_collision.install(out)
    actor_turn.install(out)
    block_motion.install(out)
    actor_effects.install(out)
    battle_damage.install(out)
    battle_turn_vitals.install(out)
    turn_order.install(out)
    battle_selection.install(out)
    status_fade.install(out)
    progression.install(out)
    round_end.install(out)
    turn_queue.install(out)
    battle_rewards.install(out)
    battle_flow.install(out)
    damage_numbers.install(out)
    families.overlay_headers(out)
    for path, text in out.files.items():
        publish(game / path, text)


if __name__ == "__main__":
    args = sys.argv[1:]
    live = False
    if args and args[0] == "--live":
        live = True
        args = args[1:]
    install(*args, live=live)
