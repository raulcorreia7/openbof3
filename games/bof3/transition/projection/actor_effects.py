"""Field actor toss and one-shot animation effect transfers."""

import re

from . import DATA, Projection, bridge, replace_handler


def install(out: Projection) -> None:
    path = "src/engine/actor/task/actor_toss.c"
    text = out.current(path)
    if "session_actor_effects.h" in text:
        raise ValueError("actor effects source is already projected")
    handlers = (
        "void Actor_TossRun",
        "void Actor_TossStart",
        "void Actor_TossLaunch",
        "void Actor_TossFall",
        "void Actor_ClearSelf",
        "void Actor_AnimOnceUpdate",
        "void Actor_AnimOnceStart",
        "void Actor_AnimOncePlay",
        "void Actor_ApplyLinkedOffset",
    )
    for signature in handlers:
        if text.count(f"MATCH {signature}(") != 1:
            raise ValueError(f"unexpected actor effects definition: {signature}")
        text = replace_handler(text, signature)
    if "MATCH " in text:
        raise ValueError("unhandled actor effect handler in actor_toss.c")
    if "g_ActorTossModeHandlers" in text or "g_ActorAnimOnceModeHandlers" in text:
        raise ValueError("unexpected actor effect dispatch table use")
    if DATA not in out.files:
        out.files[DATA] = out.source(DATA)
    arcs = out.take_table(
        r"ActorToss s_ActorTossArcs\[ACTOR_TOSS_ARC_COUNT\]\s*=\s*(\{[^;]+\});",
        "actor toss arcs",
    )
    if [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", arcs)] != [
        0x300000,
        0x80000,
        0x200000,
        0x80000,
        0x100000,
        0x80000,
    ]:
        raise ValueError("review changed actor toss arc values")
    toss_table = out.take_table(
        r"Callback g_ActorTossModeHandlers\[ACTOR_TOSS_MODE_COUNT\]\s*=\s*([^;]+);",
        "actor toss dispatch",
    )
    if re.findall(r"Actor_(\w+)", toss_table) != [
        "TossStart",
        "TossLaunch",
        "TossFall",
        "ClearSelf",
    ]:
        raise ValueError("unexpected actor toss dispatch order")
    anim_table = out.take_table(
        r"Callback g_ActorAnimOnceModeHandlers\[ACTOR_ANIM_ONCE_MODE_COUNT\]\s*=\s*([^;]+);",
        "actor animation dispatch",
    )
    if re.findall(r"Actor_(\w+)", anim_table) != [
        "AnimOnceStart",
        "AnimOncePlay",
        "ClearSelf",
    ]:
        raise ValueError("unexpected actor animation dispatch order")
    out.files[path] = text + "\n" + bridge("actor_effects.inc")
    out.headers("src/engine/actor/task", "session_actor_effects.h")
