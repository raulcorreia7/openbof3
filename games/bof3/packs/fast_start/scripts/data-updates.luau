--!strict
-- Stage 1b: patch the timing row and settle the final Quit caption.

local timing_patch: PrototypePatch = {
    title_banner = 120,
    repeat_delay = 4,
}

assert(data.patch("timing", "campaign", timing_patch), "Missing campaign timing from bof3.fast_start")

local label_patch: PrototypePatch = {
    text = "Exit",
}

assert(data.patch("menu_label", "command.quit", label_patch), "Missing Quit label from bof3.fast_start")
