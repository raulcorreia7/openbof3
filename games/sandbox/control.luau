-- Stage 2 runtime initialization for the standalone Horizon Rover Total Conversion.
local beacon = ecs.create()
ecs.set_transform(beacon, vector.create(12, 0, 8))
local pos = ecs.get_transform(beacon)
assert(pos.x == 12 and pos.z == 8, "unexpected beacon transform")
