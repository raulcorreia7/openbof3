--!strict
-- Zero selects the storage width of the current campaign provider.
type Limits = {
    type: "progression",
    id: "limits",
    hp: number,
    ap: number,
    stat: number,
}

local limits: Limits = {
    type = "progression",
    id = "limits",
    hp = 0,
    ap = 0,
    stat = 0,
}

data.extend({ limits })
