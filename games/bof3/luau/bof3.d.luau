--!strict
-- Game-specific Luau 0.750 ambient extensions for BOF3 packs.
-- Loaded alongside sdk/luau/openbof.d.luau for scripts under games/bof3/.

export type Bof3Entity = number

export type Bof3GameExtensions = {
    zenny: () -> number,
    add_zenny: (delta: number) -> number,
    unlock_gene: (geneId: string, entity: Bof3Entity?) -> boolean,
    enroll_master: (masterId: string, entity: Bof3Entity?) -> boolean,
}

declare bof3_game: Bof3GameExtensions
