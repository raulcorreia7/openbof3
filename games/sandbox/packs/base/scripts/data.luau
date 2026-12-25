--!strict
-- Stage 1 data prototypes for the standalone sandbox total conversion.

type SandboxArenaConfig = {
    type: "sandbox_config",
    id: "arena_default",
    player_speed: number,
    drone_speed: number,
    orb_count: number,
    drone_count: number,
    orb_points: number,
}

type SandboxOrbPreset = {
    type: "sandbox_orb",
    id: string,
    points: number,
    respawn_ticks: number,
}

local arena_default: SandboxArenaConfig = {
    type = "sandbox_config",
    id = "arena_default",
    player_speed = 0.55,
    drone_speed = 0.24,
    orb_count = 6,
    drone_count = 3,
    orb_points = 10,
}

local orb_gold: SandboxOrbPreset = {
    type = "sandbox_orb",
    id = "orb_gold",
    points = 10,
    respawn_ticks = 90,
}

local orb_prism: SandboxOrbPreset = {
    type = "sandbox_orb",
    id = "orb_prism",
    points = 25,
    respawn_ticks = 150,
}

data.extend({ arena_default, orb_gold, orb_prism })
