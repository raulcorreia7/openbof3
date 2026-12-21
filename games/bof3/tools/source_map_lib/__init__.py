"""Cohesive package modules behind the ``source_map`` generator."""

from .build import build
from .catalog import catalog, owner, placements, snapshot
from .cli import main
from .index import index, link
from .model import EXE, GAME, OUTPUT, REVISION, ROOT, SCENE
from .parser import OPS, RULES, definition, entries, enum_value, enums, scan, syntax
from .ports import FIELD_TEST, PORTS, SPELLS, WOODS, record_ports
from .schema import SCHEMA

__all__ = [
    "EXE",
    "FIELD_TEST",
    "GAME",
    "OPS",
    "OUTPUT",
    "PORTS",
    "REVISION",
    "ROOT",
    "RULES",
    "SCENE",
    "SCHEMA",
    "SPELLS",
    "WOODS",
    "build",
    "catalog",
    "definition",
    "entries",
    "enum_value",
    "enums",
    "index",
    "link",
    "main",
    "owner",
    "placements",
    "record_ports",
    "scan",
    "snapshot",
    "syntax",
]
