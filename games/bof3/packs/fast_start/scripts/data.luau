--!strict
-- Stage 1a: declare quick campaign timing and the initial Quit caption.

type CampaignTiming = {
    type: "timing",
    id: "campaign",
    repeat_delay: number,
    repeat_interval: number,
    reward_duration: number,
}

type MenuLabel = {
    type: "menu_label",
    id: "command.quit",
    text: string,
}

type FastStartRecord = CampaignTiming | MenuLabel
type FastStartRecordList = { FastStartRecord }

local quick_timing: CampaignTiming = {
    type = "timing",
    id = "campaign",
    repeat_delay = 6,
    repeat_interval = 2,
    reward_duration = 0,
}

local quit_label: MenuLabel = {
    type = "menu_label",
    id = "command.quit",
    text = "Done",
}

local records: FastStartRecordList = { quick_timing, quit_label }
data.extend(records)
