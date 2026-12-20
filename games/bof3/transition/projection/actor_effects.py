"""Field actor toss and one-shot animation effect transfers."""

from . import Projection, bridge, replace_handler


def install(out: Projection) -> None:
    path = "src/engine/actor/task/actor_toss.c"
    text = out.files[path] if path in out.files else out.source(path)
    for signature in (
        "void Actor_TossStart",
        "void Actor_TossLaunch",
        "void Actor_TossFall",
        "void Actor_AnimOnceStart",
        "void Actor_AnimOncePlay",
    ):
        text = replace_handler(text, signature)
    if text.count("MATCH void Actor_TossRun") != 1:
        raise ValueError("unexpected actor toss run handler")
    if text.count("MATCH void Actor_ClearSelf") != 1:
        raise ValueError("unexpected actor toss clear handler")
    if text.count("MATCH void Actor_AnimOnceUpdate") != 1:
        raise ValueError("unexpected actor animation dispatch")
    if text.count("MATCH void Actor_ApplyLinkedOffset") != 1:
        raise ValueError("unexpected linked actor offset handler")
    out.files[path] = text + "\n" + bridge("actor_effects.inc")
    out.headers("src/engine/actor/task", "session_actor_effects.h")
