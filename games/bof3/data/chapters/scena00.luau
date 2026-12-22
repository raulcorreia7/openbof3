--!strict
-- Chapter scena00: Opening Mine narrative beats and initial party configuration.

type ChapterRecord = {
    type: "chapter",
    id: string,
    display_name: string,
    entry_area: string,
    opening_flag: string,
    next_chapter: string,
}

type ChapterBeatRecord = {
    type: "chapter_beat",
    id: string,
    chapter: string,
    order: number,
    trigger_area: string,
    trigger_event: string,
    dialogue_key: string,
}

type Scena00Record = ChapterRecord | ChapterBeatRecord
type Scena00RecordList = { Scena00Record }

local records: Scena00RecordList = {
    {
        type = "chapter",
        id = "scena00",
        display_name = "Opening Mine",
        entry_area = "area024",
        opening_flag = "chapter.scena00.started",
        next_chapter = "scena01",
    },
    {
        type = "chapter_beat",
        id = "scena00_awake",
        chapter = "scena00",
        order = 1,
        trigger_area = "area024",
        trigger_event = "chapter.scena00.awake",
        dialogue_key = "scena00.awake.intro",
    },
    {
        type = "chapter_beat",
        id = "scena00_guardian_spotted",
        chapter = "scena00",
        order = 2,
        trigger_area = "area024",
        trigger_event = "boss.spawn.boss001",
        dialogue_key = "scena00.guardian.warning",
    },
    {
        type = "chapter_beat",
        id = "scena00_clear",
        chapter = "scena00",
        order = 3,
        trigger_area = "area024",
        trigger_event = "chapter.scena00.cleared",
        dialogue_key = "scena00.escape.prompt",
    },
}

data.extend(records)
