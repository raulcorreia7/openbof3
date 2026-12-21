"""Battle/03 turn HP and AP application for party and enemy combatants."""

from pathlib import Path

from . import Projection, bridge, remove_handlers

BATTLE = "src/overlays/battle/battle/03"


def _remove(out: Projection, path: str, handlers: tuple[str, ...]) -> str:
    text = out.current(path)
    if "session_battle_turn_vitals.h" in text or "BattleTurnVitalsHpInput" in text:
        raise ValueError(f"battle turn vitals already projected in {path}")
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(
                f"expected one battle turn vitals handler in {path}: {signature}"
            )
    text = remove_handlers(text, *handlers)
    for signature in handlers:
        if f"MATCH {signature}(" in text:
            raise ValueError(
                f"battle turn vitals handler remained in {path}: {signature}"
            )
    return text


def install(out: Projection) -> None:
    party = f"{BATTLE}/battle_party.c"
    enemy = f"{BATTLE}/battle_enemy_ai.c"
    party_text = _remove(
        out, party, ("void Battle_PartyApplyHPChange", "void Battle_PartyPayCommandAP")
    )
    enemy_text = _remove(
        out, enemy, ("void Battle_EnemyApplyHPChange", "void Battle_EnemyPayCommandAP")
    )
    out.files[party] = (
        party_text.rstrip() + "\n\n" + bridge("battle_turn_vitals_party.inc")
    )
    out.files[enemy] = (
        enemy_text.rstrip() + "\n\n" + bridge("battle_turn_vitals_enemy.inc")
    )
    out.headers(Path(party).parent.as_posix(), "session_battle_turn_vitals.h")
