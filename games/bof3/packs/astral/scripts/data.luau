-- Demonstrate a new Master, a Dragon Gene and six active members.
local records = {
    {
        type = "master", id = "astral", hp_mod = 10, pwr_mod = 3,
        milestone_level = 5, milestone_skill = 9001,
    },
    { type = "dragon_gene", id = "aurora", hp_mult = 2.5, pwr_mult = 3.0 },
}

for slot = 1, 6 do
    local level = if slot == 1 then 500 else 12
    table.insert(records, {
        type = "party_member",
        id = "star_" .. tostring(slot),
        master = "astral",
        exp = 100 * (level - 1) * level / 2,
    })
end

data.extend(records)
