--!strict
-- Demonstrate a new Master, a Dragon Gene, and six active party members.

type MasterPrototype = {
    type: "master",
    id: string,
    hp_mod: number,
    pwr_mod: number,
    milestone_level: number,
    milestone_skill: number,
}

type DragonGenePrototype = {
    type: "dragon_gene",
    id: string,
    hp_mult: number,
    pwr_mult: number,
}

type PartyMemberPrototype = {
    type: "party_member",
    id: string,
    master: string,
    level: number,
}

type AstralRecord = MasterPrototype | DragonGenePrototype | PartyMemberPrototype
type AstralRecordList = { AstralRecord }

local records: AstralRecordList = {
    {
        type = "master",
        id = "astral",
        hp_mod = 10,
        pwr_mod = 3,
        milestone_level = 5,
        milestone_skill = 9001,
    },
    {
        type = "dragon_gene",
        id = "aurora",
        hp_mult = 2.5,
        pwr_mult = 3.0,
    },
}

for slot = 1, 6 do
    local level: number = if slot == 1 then 500 else 12
    local member: PartyMemberPrototype = {
        type = "party_member",
        id = "star_" .. tostring(slot),
        master = "astral",
        level = level,
    }
    table.insert(records, member)
end

data.extend(records)
