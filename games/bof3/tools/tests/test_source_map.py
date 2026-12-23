"""Independent syntax fixture and optional checks against the local full index."""

import sqlite3
import sys
import unittest
from contextlib import closing
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from source_index.index import index
from source_index.model import GAME, OUTPUT, REVISION, ROOT, SCENE
from source_index.ports import PORTS


class SourceMapTest(unittest.TestCase):
    def test_port_files_exist(self):
        for _image, name, impl, test, _scope in PORTS:
            with self.subTest(port=name):
                self.assertTrue((ROOT / "games/bof3" / impl).is_file(), impl)
                self.assertTrue((ROOT / "games/bof3" / test).is_file(), test)

    def setUp(self):
        self.db = sqlite3.connect(":memory:")
        self.addCleanup(self.db.close)
        body = """\
typedef enum { FIRST = 1U << 2, NEXT, UNKNOWN = CUSTOM(1), ALSO_UNKNOWN, LAST=0xff } Key;
void Prototype(void);
/* func_80100004 */
MATCH void OnEnter(void) { /* Ghost(); */ const char* text = "OnEnter();"; }
#include "overlays/scenario/shared/Run.inc.c"
Callback Aligned[2] ALIGNED(4) = { Run, (Callback)(void (*)(void)) OnEnter };
Callback Actions[] = { NULL, (Callback) OnEnter, OTHER(1,2), Run };
int Scores[] = { 12, 0x20, -1, 0, {3,4}, 6 };
MATCH void Tick(void) { SYS_DISPATCH_BYTE(Actions, id); OnEnter(); }
MATCH void A(void) { Tick(); } MATCH void B(void) { OnEnter(); }
"""
        files = {
            "src/overlays/scenario/shared/Run.inc.c": "MATCH void Run(void) { OnEnter(); }\n"
        }
        for n in ("00", "01"):
            files[f"config/emi/scenario/scena{n}/00/splat.yaml"] = "sha1: " + "a" * 40
            files[f"src/overlays/scenario/scena{n}/00/frame.c"] = body
        index(self.db, files)

    def test_scopes_and_dispatch(self):
        def links(name):
            return self.db.execute(
                "SELECT kind,slot,target,target_image FROM links WHERE image=? AND caller=? ORDER BY kind,slot",
                (SCENE, name),
            ).fetchall()

        self.assertEqual(
            links("Actions"), [("slot", 1, "OnEnter", SCENE), ("slot", 3, "Run", SCENE)]
        )
        self.assertEqual(
            links("Tick"),
            [("call", None, "OnEnter", SCENE), ("dispatch", None, "Actions", SCENE)],
        )
        self.assertEqual(
            links("Aligned"), [("slot", 0, "Run", SCENE), ("slot", 1, "OnEnter", SCENE)]
        )
        self.assertEqual(links("Run"), [("call", None, "OnEnter", SCENE)])
        self.assertEqual(links("A"), [("call", None, "Tick", SCENE)])
        self.assertFalse(links("OnEnter"))
        self.assertFalse(
            self.db.execute(
                "SELECT 1 FROM definitions WHERE name IN ('Prototype','text')"
            ).fetchall()
        )
        self.assertEqual(
            self.db.execute(
                "SELECT address,line FROM definitions WHERE name='OnEnter' LIMIT 1"
            ).fetchone(),
            (0x80100004, 4),
        )

    def test_numeric_tables_and_ids(self):
        self.assertEqual(
            dict(self.db.execute("SELECT name,value FROM ids")),
            {"FIRST": 4, "NEXT": 5, "UNKNOWN": None, "ALSO_UNKNOWN": None, "LAST": 255},
        )
        self.assertEqual(
            dict(self.db.execute("SELECT slot,value FROM constants")),
            {0: 12, 1: 32, 2: -1, 3: 0, 5: 6},
        )

    def test_invalid_scene_objects(self):
        for count, error in [
            (65, "Unexpected g_SceneObjects shape"),
            (66, "Unknown g_SceneObjects callback Missing"),
        ]:
            with self.subTest(count=count), closing(sqlite3.connect(":memory:")) as db:
                callbacks = ["SCENE_HANDLER(Missing)"] + [
                    "SCENE_HANDLER(func_801F2C04)"
                ] * (count - 1)
                source = (
                    "#define SCENE_HANDLERS(SCENE_HANDLER) "
                    + ", ".join(callbacks)
                    + "\n"
                    "DECLARE_SCENE_HANDLERS(SCENE_HANDLERS, Missing);\n"
                    "SceneActorCallback g_SceneObjects[66] = {SCENE_HANDLERS(BIND_SCENE_HANDLER)};\n"
                )
                with self.assertRaisesRegex(ValueError, error):
                    index(db, {"src/engine/game/00/data.c": source})

    @unittest.skipUnless(
        OUTPUT.is_file(), "Generate the pinned map to check disc-specific rows"
    )
    def test_discovery(self):
        with closing(sqlite3.connect(OUTPUT.as_uri() + "?mode=ro", uri=True)) as db:
            self.assertEqual(
                db.execute("SELECT count(*) FROM ports").fetchone(), (len(PORTS),)
            )
            for table, slot, expected in [
                ("g_AreaScriptTests", 11, "Game_IsLeaderEqual"),
                ("g_AreaScriptTests", 16, "Game_IsGeneFound"),
                ("g_SceneEvents", 44, "Scene_RunGeneFound"),
            ]:
                self.assertEqual(
                    db.execute(
                        "SELECT target FROM links WHERE caller=? AND slot=?",
                        (table, slot),
                    ).fetchall(),
                    [(expected,)],
                )
            addresses = dict(
                db.execute(
                    "SELECT c.slot,c.value FROM constants c JOIN definitions d ON c.owner=d.id "
                    "WHERE d.image=? AND d.name='g_SceneObjects'",
                    (GAME,),
                )
            )
            self.assertEqual(len(addresses), 66)
            self.assertEqual(addresses[1], 0x801A8714)  # Scene_DefaultHandler
            self.assertEqual(addresses[0x23], 0x801F58F4)
            self.assertEqual(
                [addresses[k] for k in (0x25, 0x26, 0x2A)], [0x801F2C04] * 3
            )

    @unittest.skipUnless(
        OUTPUT.is_file(), "Generate the pinned map to check disc-specific rows"
    )
    def test_scene_handlers(self):
        with closing(sqlite3.connect(OUTPUT.as_uri() + "?mode=ro", uri=True)) as db:
            rows = db.execute(
                "SELECT image,slot,target FROM links WHERE kind='slot' AND "
                "caller IN ('g_SceneStateHandlers','s_SceneStateHandlers')"
            ).fetchall()
            self.assertEqual(len({r[0] for r in rows}), 20)
            # Twenty state arrays declare 235 slots. SCENA10 has two null entries.
            self.assertEqual(len(rows), 233)
            woods = "emi/scenario/scena01/00"
            self.assertIn((woods, 20, "Scene_ShowHouseWarning"), rows)
            self.assertEqual(
                db.execute(
                    "SELECT target FROM links WHERE image=? AND caller='g_SceneWoodsActorHandlers' "
                    "AND kind='slot' AND slot=2",
                    (woods,),
                ).fetchall(),
                [("Scene_BeginCabinRest",)],
            )
            self.assertEqual(
                db.execute(
                    "SELECT c.slot FROM constants c JOIN definitions d ON d.id=c.owner "
                    "WHERE d.image='emi/scenario/scena10/00' AND d.name='g_SceneStateHandlers' "
                    "AND c.value=0 ORDER BY c.slot"
                ).fetchall(),
                [(8,), (9,)],
            )

    @unittest.skipUnless(
        OUTPUT.is_file(), "Generate the pinned map to check disc-specific rows"
    )
    def test_mine(self):
        with closing(sqlite3.connect(OUTPUT.as_uri() + "?mode=ro", uri=True)) as db:
            self.assertEqual(
                db.execute("SELECT revision FROM metadata").fetchone(), (REVISION,)
            )
            self.assertEqual(
                db.execute("SELECT count(*) FROM images").fetchone(), (428,)
            )
            self.assertEqual(
                db.execute(
                    "SELECT value FROM ids WHERE name='AREA_ID_DAUNA_MINE_WHELP'"
                ).fetchone(),
                (24,),
            )
            self.assertEqual(
                db.execute(
                    "SELECT target,target_address FROM links WHERE image=? AND caller='g_Scenario00Handlers' AND slot=2",
                    (SCENE,),
                ).fetchone(),
                ("Scene_TestStepTrigger", 0x801FC818),
            )
            self.assertEqual(
                db.execute(
                    "SELECT target FROM links WHERE image=? AND caller='g_SceneStateHandlers' AND slot=11",
                    (SCENE,),
                ).fetchone(),
                ("Scene_RunCageEscape",),
            )
            self.assertEqual(
                db.execute(
                    "SELECT count(*) FROM links WHERE image=? AND caller='Scene_TestStepTrigger' AND target='SYS_TestFlag' AND target_address=0x8015B5D4",
                    (SCENE,),
                ).fetchone(),
                (2,),
            )


if __name__ == "__main__":
    unittest.main()
