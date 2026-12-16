--!strict
-- The first directional press is immediate. Delays count menu input polls.
type CampaignTiming = {
    type: "timing",
    id: "campaign",
    repeat_delay: number,
    repeat_interval: number,
    reward_duration: number,
}

local quick: CampaignTiming = {
    type = "timing",
    id = "campaign",
    repeat_delay = 6,
    repeat_interval = 2,
    reward_duration = 0,
}

data.extend({ quick })
