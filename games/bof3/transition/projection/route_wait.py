"""Install wait and side-step bindings next to the actor movement dispatcher."""

from . import MOTION, Projection, bridge, remove_handlers


def install(out: Projection) -> None:
    path = f"{MOTION}/actor_route_wait.c"
    remaining = remove_handlers(
        out.current(path),
        "void Actor_RunRouteWait",
        "void Actor_StartRouteWait",
        "void Actor_DispatchMode",
        "void Actor_TryStepAside",
        "u8 Actor_FindFreeFacing",
        "void Actor_SyncRouteMovingState",
    )
    if "MATCH " in remaining:
        raise ValueError("unexpected route wait provider")
    out.files[path] = remaining
    order = out.take_table(
        r"u8 s_EntityRouteIndices\[FACING_COUNT\]\[ENTITY_ROUTE_DIR_COUNT\]\s*=\s*(\{[^;]+\});",
        "step aside direction preferences",
    )
    owner = f"{MOTION}/actor_move.c"
    out.files[owner] = (
        out.current(owner)
        + f"\nstatic const u8 route_directions[FACING_COUNT][ENTITY_ROUTE_DIR_COUNT] = {order};\n"
        + bridge("route_wait.inc")
    )
