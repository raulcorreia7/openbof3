read_match(input_repeated_buttons engine/input/pad/input_repeated_buttons.c "s32 INPUT_GetRepeatedButtons")
# Compile the actual projected target macro beside its pinned source.
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(projection_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../transition")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${projection_dir}/projection/__init__.py" "${projection_dir}/projection/menu.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" -I -B -c [=[
import re
import sys
sys.path.insert(0, sys.argv[1])
from projection import Projection, menu

def target(header):
    macro, = (line for line in header.replace("\\\n", " ").splitlines()
              if line.startswith("#define BATTLE_INIT_TARGET_SIDE("))
    macro = " ".join(macro.split())
    if not macro.endswith("g_Battle.selection_latch = 1"):
        raise ValueError("unexpected battle target macro boundary")
    return macro

out = Projection(sys.argv[2], sys.argv[3])
menu.repeat(out)
path = "src/overlays/battle/battle/15/battle_15.h"
if path not in out.files:
    raise ValueError(f"unprojected battle target input in {path}")
flags, = re.findall(r"typedef enum BattleTargetFlags[^}]+} BattleTargetFlags;", out.source("include/battle/records.h"))
print(flags)
print(target(out.source(path)).replace("BATTLE_INIT_TARGET_SIDE", "ORIGINAL_INIT_TARGET_SIDE"))
print(target(out.files[path]))
]=] "${projection_dir}" "${COMPAT_DECOMP_DIR}" "${revision}"
            OUTPUT_VARIABLE target_macros COMMAND_ERROR_IS_FATAL ANY)
# Exercise the actual projected image definitions, including the per-image timer stride.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${projection_dir}/projection/battle.py" "${projection_dir}/effect_clock.inc")
execute_process(COMMAND "${Python3_EXECUTABLE}" -I -B -c [=[
import sys
sys.path.insert(0, sys.argv[1])
from projection import Projection, battle
out = Projection(sys.argv[2], sys.argv[3])
battle.effects(out)
for path, projected in out.files.items():
    if path.endswith(".inc.c"):
        print(out.source(path).replace("void Effect_", "void oracle_"))
        print("#undef BMAGIC_TICK_ON_TIMER_ZERO" if path.endswith("Effect_TickOnTimerZero.inc.c") else "")
        print(projected)
]=] "${projection_dir}" "${COMPAT_DECOMP_DIR}" "${revision}"
            OUTPUT_VARIABLE shared_effects COMMAND_ERROR_IS_FATAL ANY)
configure_file(effects.c.in effects.c @ONLY)
target_sources(bof3_compat_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/effects.c")
configure_file(input.c.in input.c @ONLY)
