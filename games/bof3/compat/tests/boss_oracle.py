"""Compile all 15 retired simple boss overlays and Dauna Mine early boss hooks verbatim into one oracle."""

import io
import re
import subprocess
import sys
import tarfile
from pathlib import PurePosixPath

git = ["git", "--no-replace-objects", "-C", sys.argv[1]]
revision = sys.argv[2]


def pinned(path: str) -> str:
    return subprocess.check_output(
        [*git, "cat-file", "blob", f"{revision}:{path}"], text=True
    )


archive = subprocess.check_output([*git, "archive", revision, "src/overlays/boss"])
with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
    boss_files = {
        str(
            PurePosixPath(member.name).relative_to("src/overlays/boss")
        ): tar.extractfile(member).read().decode()
        for member in tar
        if member.isfile()
    }

effect_play_once = pinned("src/shared/Effect_PlayOnce.inc.c")


def extract_boss_h_helpers() -> str:
    src = boss_files["boss.h"]
    # Strip top includes / extern declarations; keep inline helpers & macros verbatim.
    lines = []
    skip = True
    for line in src.splitlines():
        if line.startswith("static inline void Boss_StartEnemyScript("):
            skip = False
        if line.startswith("void Battle_EnemyRunHPChange("):
            break
        if not skip:
            lines.append(line)
    return "\n".join(lines)


def emit_unit(prefix: str, rel_path: str) -> None:
    folder = rel_path.rsplit("/", 1)[0] + "/"
    loaded: set[str] = set()

    def expand(path: str) -> str:
        if path in loaded:
            return ""
        loaded.add(path)
        if path == "shared/Effect_PlayOnce.inc.c":
            text = effect_play_once
        else:
            text = boss_files[path]

        def repl(match: re.Match[str]) -> str:
            target = match[1]
            if target in {
                "game.h",
                "battle/functions.h",
                "platform/platform.h",
                "menu/save_data.h",
                "overlays/boss/boss.h",
            }:
                return ""
            if target == "shared/Effect_PlayOnce.inc.c":
                return expand(target)
            if target.startswith("overlays/boss/"):
                return expand(target.removeprefix("overlays/boss/"))
            return expand(folder + target)

        return re.sub(r'^#include "([^"]+)"', repl, text, flags=re.MULTILINE)

    code = expand(rel_path)
    if prefix in {"gary", "crew"}:
        # Keep the enemy dispatch and data. Encounter hooks are checked separately.
        start = code.index(
            "static void Boss_RunGaryScript"
            if prefix == "gary"
            else "static void Boss_EnemyScriptMode"
        )
        end = code.index("MATCH void Boss_Install")
        data = code.index(
            "/* D_800C217C */" if prefix == "gary" else "/* D_800C272C */", end
        )
        code = code[start:end] + code[data:]
        code = re.sub(
            r"^static .*Boss_.*(?:Event|Ending|Battle)\(.*?\);$",
            "",
            code,
            flags=re.MULTILINE,
        )
        if prefix == "crew":
            script = boss_files["boss004/13/battle_hooks3.c"]
            code = (
                code[: code.index("const u8 D_800C1820")]
                + script[script.index("u8 g_BossEnemyScript[") :]
            )
            code = code.replace("BOSS_STEP_COUNT", "BOSS_SUB_STEP_COUNT")
    # Strip header extern declarations and image-local header boilerplate; keep all functions & data verbatim.
    code = re.sub(r"^\s*#ifndef\s+OVERLAY_BOSS_.*?\n", "", code, flags=re.MULTILINE)
    code = re.sub(r"^\s*#define\s+OVERLAY_BOSS_.*?\n", "", code, flags=re.MULTILINE)
    code = re.sub(r"^\s*#endif\s*$", "", code, flags=re.MULTILINE)
    # Keep shared helper macros/functions unqualified while qualifying per-image symbols.
    keep = {
        "Boss_StartEnemyScript",
        "Boss_StartEnemyScriptAction",
        "BOSS_INSTALL_HOOKS",
        "BOSS_CHOOSE_SCENARIO_ENDING",
        "BOSS_SEND_PARTY_TO_ENDING_POSE",
        "BOSS_END_DEFEAT",
        "BOSS_SINGLE_STEP_COUNT",
        "BOSS_PAIR_STEP_COUNT",
        "BOSS_SUB_STEP_COUNT",
        "BOSS_SCRIPT_MODE_COUNT",
        "BOSS_ENEMY_ACTION_COUNT",
        "BOSS_ENEMY_SOUND_COUNT",
        "BOSS_HIT_STEP_COUNT",
        "BOSS_ENEMY_SCRIPT_COUNT",
        "BOSS_STEP_COUNT",
    }

    def qualify(match: re.Match[str]) -> str:
        tok = match[0]
        if tok in keep:
            return tok
        return f"{prefix}_{tok}"

    code = re.sub(r"\b(?:g_)?(?:Boss\w+|Effect_PlayOnce)\b", qualify, code)
    # Forward-declare this unit's data/handler arrays before its functions (replacing stripped boss.h externs).
    fwds = []
    for m in re.finditer(
        r"^(PORT\(const\)\s+)?(u8|u16|Callback)\s+("
        + re.escape(prefix)
        + r"_g_Boss\w+)\s*\[[^\]]+\]\s*=",
        code,
        flags=re.MULTILINE,
    ):
        qual = m.group(1) or ""
        fwds.append(f"extern {qual}{m.group(2)} {m.group(3)}[];")
    print(f"/* ---- {prefix}: {rel_path} ---- */")
    for fwd in fwds:
        print(fwd)
    print(code)
    for macro in sorted(
        set(re.findall(r"^\s*#define\s+(BOSS\w+)\b", code, flags=re.MULTILINE))
    ):
        if macro not in keep:
            print(f"#undef {macro}")


print(extract_boss_h_helpers())

SIMPLE_UNITS = (
    ("b014", "boss014/16/boss014_16.c"),
    ("b015", "boss015/16/boss015_16.c"),
    ("b017", "boss017/16/boss017_16.c"),
    ("b022", "boss022/13/contest_garr.c"),
    ("b023", "boss023/16/boss023_16.c"),
    ("b024", "boss024/16/boss024_16.c"),
    ("b029", "boss029/16/boss029_16.c"),
    ("b030", "boss030/16/boss030_16.c"),
    ("b031", "boss031/13/boss031_13.c"),
    ("b032", "boss032/16/boss032_16.c"),
    ("b037", "boss037/16/boss037_16.c"),
    ("b038", "boss038/16/black_ship_ammonite.c"),
    ("b040", "boss040/16/boss040_16.c"),
    ("b042", "boss042/16/boss042_16.c"),
    ("b049", "boss049/16/boss049_16.c"),
)

emit_unit("gary", "boss001/13/boss001_13.c")
emit_unit("crew", "boss004/13/battle_hooks.c")

for prefix, path in SIMPLE_UNITS:
    emit_unit(prefix, path)


# Also emit verbatim Dauna Mine early encounter hooks (boss001 Gary/Mogu & boss004 Engineer/Foreman).
def emit_dauna_funcs(prefix: str, path: str, signatures: tuple[str, ...]) -> None:
    src = boss_files[path]
    print(f"/* ---- Dauna Mine {prefix}: {path} ---- */")
    for sig in signatures:
        start = src.find(sig)
        if start < 0:
            raise ValueError(f"missing {sig} in {path}")
        end = src.find("\n}", start)
        if end < 0:
            raise ValueError(f"incomplete {sig} in {path}")
        body = src[start : end + 2]
        body = re.sub(
            r"\bBoss_(?!StartEnemyScript|StartEnemyScriptAction)\w+\b",
            lambda m: f"{prefix}_{m[0]}",
            body,
        )
        print(body)


print("static u8 b001_Boss_RunBattleEvent(u32 mode) { (void)mode; return 0; }")
print("static void b001_Boss_ChooseBattleEnding(void);")
print("static void b001_Boss_EndBattle(void);")
emit_dauna_funcs(
    "b001",
    "boss001/13/boss001_13.c",
    (
        "MATCH void Boss_InstallMoguHooks(void)",
        "MATCH static void Boss_ChooseBattleEnding(void)",
        "MATCH static void Boss_EndBattle(void)",
    ),
)

m_pair = re.search(
    r"^#define BOSS_END_PAIR_BATTLE\b.*?(?=\n\n|\n#endif|\Z)",
    boss_files["boss004/13/boss004_13.h"],
    flags=re.MULTILINE | re.DOTALL,
)
if m_pair:
    print(m_pair.group(0))
print("static u8 b004_Boss_RunEngineerForemanEvent(u32 mode) { (void)mode; return 0; }")
print("static void b004_Boss_ChooseEngineerForemanEnding(void);")
print("static void b004_Boss_EndEngineerForemanBattle(void);")
emit_dauna_funcs(
    "b004",
    "boss004/13/battle_hooks2.c",
    (
        "MATCH void Boss_InstallEngineerForemanHooks(void)",
        "MATCH static void Boss_ChooseEngineerForemanEnding(void)",
        "MATCH static void Boss_EndEngineerForemanBattle(void)",
    ),
)
