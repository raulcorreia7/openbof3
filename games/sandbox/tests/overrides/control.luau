--!strict
local ticks: number = 0
local function step(dt: number): ()
    ticks += 1
    if ticks == 1 and dt > 0 then
        log.info("rover override active")
    end
end

assert(not systems.register("Sim", "sandbox.rover_step", step), "rover system must exist before control")
assert(systems.replace("sandbox.rover_step", step), "rover replacement failed")
