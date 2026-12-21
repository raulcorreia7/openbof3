"""Battle damage pipeline rules, composed after the party defense and poison projection."""

from pathlib import Path

from . import Projection, bridge, remove_handlers


def replace_once(text: str, old: str, new: str, what: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f"unexpected battle damage {what}")
    return text.replace(old, new)


def install(out: Projection) -> None:
    folder = "src/overlays/battle/battle/03"
    path = f"{folder}/battle_damage.c"
    text = out.current(path)
    # Keep the party defense and poison overlay already installed by battle.combat.
    for signature in (
        "MATCH static u32 Battle_CalcPartyDefense",
        "MATCH void Battle_SetPoisonDamage",
    ):
        if text.count(signature) != 1:
            raise ValueError(f"missing projected party damage handler: {signature}")

    text = remove_handlers(
        text,
        "static u32 Battle_RollHitOnParty",
        "static u32 Battle_RollHitOnEnemy",
        "static u32 Battle_RollBaseDamage",
        "static u32 Battle_ScaleDamage",
    )

    text = replace_once(
        text,
        """    if (BATTLER_IS_PLAYER(attacker_slot) && !BATTLER_IS_PLAYER(target_slot)) {
        if ((g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DEMONSBANE ||
             g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_HOLY_AVENGER ||
             g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_ARIES_SPEAR) &&
            ENEMY_COMBATANT(target_slot).enemy_id.byte.family == ENEMY_FAMILY_DEMON) {
            damage *= 2;
        }
        if ((g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGON_BLADE ||
             g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGON_SPEAR ||
             g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGONFANG) &&
            ENEMY_COMBATANT(target_slot).enemy_id.byte.family == ENEMY_FAMILY_DRAGON) {
            damage *= 2;
        }
    }""",
        """    if (BATTLER_IS_PLAYER(attacker_slot) && !BATTLER_IS_PLAYER(target_slot)) {
        damage = (s16)session_battle_family_damage(
            damage,
            g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DEMONSBANE ||
                g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_HOLY_AVENGER ||
                g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_ARIES_SPEAR,
            ENEMY_COMBATANT(target_slot).enemy_id.byte.family == ENEMY_FAMILY_DEMON,
            g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGON_BLADE ||
                g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGON_SPEAR ||
                g_Game.members[attacker_slot].chr.equip.weapon == WEAPON_DRAGONFANG,
            ENEMY_COMBATANT(target_slot).enemy_id.byte.family == ENEMY_FAMILY_DRAGON);
    }""",
        "family bonus",
    )
    text = replace_once(
        text,
        "if (status & (STATUS_PARALYZED | STATUS_CONFUSED | STATUS_SLEEPING)) {",
        "if (session_battle_status_blocks_hit(status)) {",
        "status hit gate",
    )
    old_zero = """            if (damage == 0) {
                damage = 1;
            }"""
    if text.count(old_zero) != 2:
        raise ValueError("unexpected status zero damage branches")
    text = text.replace(
        old_zero,
        """            if (damage == 0) {
                damage = (s16)session_battle_status_blocked_damage(damage, status);
            }""",
    )
    text = replace_once(
        text,
        """        if ((status & STATUS_PARALYZED) && damage == 0) {
            damage = 1;
        }""",
        """        if ((status & STATUS_PARALYZED) && damage == 0) {
            damage = (s16)session_battle_status_blocked_damage(damage, status);
        }""",
        "paralyzed zero damage",
    )
    text = replace_once(
        text,
        "damage = (damage * spread.percent[RANDOM_MOD(8)]) / PERCENT_FULL;",
        "damage = (s16)session_battle_spread_damage(damage, spread.percent[RANDOM_MOD(8)]);",
        "spread",
    )
    text = replace_once(
        text,
        "damage = damage * 2 + (s16)Battle_RollBaseDamage(attacker_slot, target_slot, 1) / 4;",
        "damage = (s16)session_battle_critical_damage(damage, (s16)Battle_RollBaseDamage(attacker_slot, target_slot, 1) / 4);",
        "critical",
    )
    text = replace_once(
        text,
        """    if (BATTLER_IS_PLAYER(target_slot) && g_SaveData.party.formation == 2) {
        damage -= damage >> 2;
    }""",
        """    if (BATTLER_IS_PLAYER(target_slot) && g_SaveData.party.formation == 2) {
        damage = (s16)session_battle_formation_damage(damage);
    }""",
        "formation reduction",
    )
    text = replace_once(
        text,
        """    if (status & STATUS_POISONED) {
        damage -= damage >> 2;
    }""",
        """    if (status & STATUS_POISONED) {
        damage = (s16)session_battle_poison_reduction(damage);
    }""",
        "poison reduction",
    )
    text = replace_once(
        text,
        """    if ((status & (STATUS_CONFUSED | STATUS_SLEEPING)) && damage == 0) {
        damage = 1;
    }
    if ((g_Battle.flags & BATTLE_STATE_CRITICAL) && damage == 0) {
        damage = 1;
    }""",
        """    if ((status & (STATUS_CONFUSED | STATUS_SLEEPING)) && damage == 0) {
        damage = (s16)session_battle_status_minimum_damage(damage, status);
    }
    if ((g_Battle.flags & BATTLE_STATE_CRITICAL) && damage == 0) {
        damage = (s16)session_battle_critical_minimum_damage(damage, 1);
    }""",
        "minimum damage",
    )
    text = replace_once(
        text,
        """    if (BATTLER_IS_PLAYER(target_slot)) {
        if (g_Game.members[target_slot].u.turn.damage_flags.value & BATTLER_DAMAGE_IMMUNE) {
            damage = 0;
        }
    } else if (ENEMY_COMBATANT(target_slot).turn.damage_flags.value & BATTLER_DAMAGE_IMMUNE) {
        damage = 0;
    }""",
        """    if (BATTLER_IS_PLAYER(target_slot)) {
        if (g_Game.members[target_slot].u.turn.damage_flags.value & BATTLER_DAMAGE_IMMUNE) {
            damage = (s16)session_battle_immune_damage(damage, 1);
        }
    } else if (ENEMY_COMBATANT(target_slot).turn.damage_flags.value & BATTLER_DAMAGE_IMMUNE) {
        damage = (s16)session_battle_immune_damage(damage, 1);
    }""",
        "immunity",
    )

    text = replace_once(
        text,
        "    damage = HOOK_VALUE(HOOK_DAMAGE, damage, attacker_slot, target_slot, element_id);",
        "    damage = (s16)session_battle_final_damage(damage, BATTLER_IS_PLAYER(attacker_slot));\n"
        "    damage = HOOK_VALUE(HOOK_DAMAGE, damage, attacker_slot, target_slot, element_id);",
        "final damage modifier",
    )

    out.files[path] = (
        '#include "session_battle_damage.h"\n'
        + text
        + "\n"
        + bridge("battle_damage.inc")
    )
    out.headers(Path(path).parent.as_posix(), "session_battle_damage.h")
