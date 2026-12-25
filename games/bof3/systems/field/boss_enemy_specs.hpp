#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/battle/boss_rules.hpp>

#include <array>
#include <span>

namespace bof3::detail {

inline constexpr u16 kSndNone = 0xFFFF;
inline constexpr u8 kMirrorBit = 0x80;

inline constexpr u32 kMineCrew = 3;
inline constexpr u32 kGary = 6;
inline constexpr u32 kMogu = 7;

inline constexpr u32 kBullyAiId = 28;
inline constexpr u8 kBullyVar3 = 3;
inline constexpr u8 kBullyVar4 = 4;
inline constexpr usize kFacingScriptCount = 12;

enum class FacingMirror : u8 {
    Same,
    MirrorFirst,
    MirrorSecond,
};

consteval std::array<u8, kFacingScriptCount> MakeFacingScripts(FacingMirror mode, u8 s0, u8 s1, u8 s2, u8 s3,
                                                               u8 s4) noexcept {
    const auto pair = [mode](u8 s) -> std::array<u8, 2> {
        switch (mode) {
        case FacingMirror::Same:
            return {s, s};
        case FacingMirror::MirrorFirst:
            return {static_cast<u8>(s | kMirrorBit), s};
        case FacingMirror::MirrorSecond:
            return {s, static_cast<u8>(s | kMirrorBit)};
        }
        return {s, s};
    };
    const auto p0 = pair(s0);
    const auto p1 = pair(s1);
    const auto p2 = pair(s2);
    const auto p3 = pair(s3);
    const auto p4 = pair(s4);
    return {p0[0], p0[1], p1[0], p1[1], p2[0], p2[1], p3[0], p3[1], p4[0], p4[1], 0x00, 0x00};
}

inline constexpr auto kMineCrewScripts = std::to_array<u8>({0, 129, 2, 131, 4, 133, 2, 131, 0, 129, 0, 0});
inline constexpr auto kGaryScripts = MakeFacingScripts(FacingMirror::MirrorSecond, 25, 26, 27, 26, 25);
inline constexpr auto kMoguScripts = MakeFacingScripts(FacingMirror::MirrorSecond, 20, 21, 22, 21, 20);
inline constexpr auto kCharredScripts = MakeFacingScripts(FacingMirror::MirrorSecond, 1, 1, 1, 1, 1);
inline constexpr auto kMoguCharredScripts = MakeFacingScripts(FacingMirror::MirrorSecond, 0, 0, 0, 0, 0);

inline constexpr auto kScriptsBoss014 = MakeFacingScripts(FacingMirror::MirrorSecond, 2, 3, 4, 3, 2);
inline constexpr auto kScriptsBoss015 = MakeFacingScripts(FacingMirror::Same, 0, 1, 2, 1, 0);
// boss017 carries 36 script bytes (12 active + 24 companion slots) and 12 sound entries.
inline constexpr std::array<u8, 36> kScriptsBoss017{
    0x81, 0x01, 0x82, 0x02, 0x83, 0x03, 0x84, 0x04, 0x81, 0x01, 0x00, 0x00, 0x81, 0x01, 0x82, 0x02, 0x83, 0x03,
    0x82, 0x02, 0x81, 0x01, 0x00, 0x00, 0x81, 0x01, 0x82, 0x02, 0x83, 0x03, 0x82, 0x02, 0x81, 0x01, 0x00, 0x00,
};
inline constexpr auto kScriptsBoss022 = MakeFacingScripts(FacingMirror::MirrorSecond, 1, 2, 3, 2, 1);
inline constexpr auto kScriptsBoss023Default = MakeFacingScripts(FacingMirror::MirrorFirst, 1, 2, 3, 2, 1);
inline constexpr auto kScriptsBoss023Var3 = MakeFacingScripts(FacingMirror::MirrorFirst, 2, 3, 4, 3, 2);
inline constexpr auto kScriptsBoss024 = MakeFacingScripts(FacingMirror::MirrorFirst, 0, 2, 3, 1, 0);
inline constexpr auto kScriptsBoss029 = MakeFacingScripts(FacingMirror::MirrorSecond, 0, 1, 2, 1, 0);
inline constexpr auto kScriptsBoss030Main = MakeFacingScripts(FacingMirror::MirrorSecond, 5, 3, 4, 2, 0);
inline constexpr auto kScriptsBoss030ScyllaAnd031 = MakeFacingScripts(FacingMirror::MirrorFirst, 0, 2, 3, 2, 0);
inline constexpr auto kScriptsBoss032 = MakeFacingScripts(FacingMirror::MirrorSecond, 0, 2, 4, 1, 0);
inline constexpr auto kScriptsBoss037 = MakeFacingScripts(FacingMirror::Same, 0, 2, 3, 1, 0);
inline constexpr auto kScriptsBoss038 = MakeFacingScripts(FacingMirror::Same, 0, 1, 2, 3, 0);
inline constexpr auto kScriptsBoss040 = MakeFacingScripts(FacingMirror::Same, 1, 2, 4, 3, 1);
inline constexpr auto kScriptsBoss042 = MakeFacingScripts(FacingMirror::MirrorSecond, 0, 1, 4, 1, 0);
inline constexpr auto kScriptsBoss049 = MakeFacingScripts(FacingMirror::Same, 0, 2, 4, 6, 0);

inline constexpr std::array<u16, 4> kSnd600Only{0x0600, kSndNone, kSndNone, kSndNone};
inline constexpr std::array<u16, 12> kSndBoss017{
    0x0600,   kSndNone, kSndNone, kSndNone, kSndNone, kSndNone,
    kSndNone, kSndNone, kSndNone, kSndNone, kSndNone, kSndNone,
};
inline constexpr std::array<u16, 4> kSnd601Only{0x0601, kSndNone, kSndNone, kSndNone};
inline constexpr std::array<u16, 4> kSnd602Only{0x0602, kSndNone, kSndNone, kSndNone};
inline constexpr std::array<u16, 4> kSndAllNone{kSndNone, kSndNone, kSndNone, kSndNone};
inline constexpr std::array<u16, 8> kSndBoss014{0x0600, 0x0600, kSndNone, 0x0601, 0x0600, 0x0600, kSndNone, kSndNone};
inline constexpr std::array<u16, 4> kSnd600x2{0x0600, 0x0600, kSndNone, kSndNone};
inline constexpr std::array<u16, 4> kSnd600And601Tail{0x0600, kSndNone, kSndNone, 0x0601};
inline constexpr std::array<u16, 4> kSnd600And601Mid{0x0600, kSndNone, 0x0601, kSndNone};
inline constexpr std::array<u16, 4> kSnd600601602{0x0600, 0x0601, 0x0602, kSndNone};
inline constexpr std::array<u16, 4> kSnd600601602x2{0x0600, 0x0601, 0x0602, 0x0602};
inline constexpr std::array<u16, 4> kSnd601600602{0x0601, 0x0600, 0x0602, kSndNone};
inline constexpr std::array<u16, 4> kSnd600602601{0x0600, 0x0602, 0x0601, kSndNone};
inline constexpr std::array<u16, 4> kSnd600x2601{0x0600, 0x0600, 0x0601, kSndNone};

constexpr BossEnemySpec MakeEnemy(std::span<const u8> scripts, std::span<const u16> sounds, bool own_mode,
                                  BossEnemyInitKind init_kind = BossEnemyInitKind::Standard,
                                  BossEnemyDefeatKind defeat_kind = BossEnemyDefeatKind::Standard,
                                  bool has_entrance = false) noexcept {
    return {true, init_kind, defeat_kind, has_entrance, own_mode, scripts, sounds};
}

struct EnemyEntry {
    u32 ai_id = 0u;
    BossEnemySpec spec{};
};

inline constexpr std::array<EnemyEntry, 25> kEnemyTable{{
    {kMineCrew,
     MakeEnemy(kMineCrewScripts, kSnd600Only, false, BossEnemyInitKind::Standard, BossEnemyDefeatKind::EndDefeat)},
    {kGary, MakeEnemy(kGaryScripts, kSnd600Only, false, BossEnemyInitKind::Standard, BossEnemyDefeatKind::EndDefeat)},
    {kMogu, MakeEnemy(kMoguScripts, kSnd601Only, false, BossEnemyInitKind::Standard, BossEnemyDefeatKind::EndDefeat)},
    {15, MakeEnemy(kScriptsBoss014, kSndBoss014, false)},
    {16, MakeEnemy(kScriptsBoss015, kSnd600And601Tail, false)},
    {18, MakeEnemy(kScriptsBoss017, kSndBoss017, false, BossEnemyInitKind::Standard, BossEnemyDefeatKind::EndDefeat)},
    {19, {true, BossEnemyInitKind::UnusedStub, BossEnemyDefeatKind::Standard, false, false, {}, {}}},
    {20, {true, BossEnemyInitKind::UnusedStub, BossEnemyDefeatKind::Standard, false, false, {}, {}}},
    {27, MakeEnemy(kScriptsBoss022, kSnd600601602, false, BossEnemyInitKind::ContestGarr,
                   BossEnemyDefeatKind::EndDefeat, true)},
    {29, MakeEnemy(kScriptsBoss024, kSnd600And601Tail, false)},
    {34, MakeEnemy(kScriptsBoss029, kSnd600x2, false)},
    {35, MakeEnemy(kScriptsBoss030Main, kSndAllNone, false)},
    {36, MakeEnemy(kScriptsBoss030ScyllaAnd031, kSnd600Only, false)},
    {37, MakeEnemy(kScriptsBoss030ScyllaAnd031, kSnd600601602x2, false, BossEnemyInitKind::Standard,
                   BossEnemyDefeatKind::RequestScript1Mirror)},
    {38,
     MakeEnemy(kScriptsBoss032, kSnd600Only, true, BossEnemyInitKind::Standard, BossEnemyDefeatKind::RequestScript0)},
    {44, MakeEnemy(kScriptsBoss037, kSnd601600602, true)},
    {45, MakeEnemy(kScriptsBoss038, kSnd600602601, true, BossEnemyInitKind::Ammonite)},
    {47, MakeEnemy(kScriptsBoss040, kSnd600Only, true)},
    {60, MakeEnemy(kScriptsBoss040, kSnd600Only, true)},
    {49, MakeEnemy(kScriptsBoss042, kSnd600x2601, true)},
    {51, MakeEnemy(kScriptsBoss038, kSnd600602601, true)},
    {52, MakeEnemy(kScriptsBoss049, kSnd600And601Mid, true)},
    {56, MakeEnemy(kScriptsBoss049, kSnd600And601Mid, true)},
    // boss014 Sample 8 (BOSS046 copy; slices &g_BossEnemyActions[4]).
    {53, MakeEnemy(kScriptsBoss014, std::span{kSndBoss014}.subspan(4), true)},
    {55, MakeEnemy(kScriptsBoss024, kSnd600And601Tail, true)},
}};

constexpr BossEnemySpec LookupEnemySpec(u32 ai_id, u8 var2) noexcept {
    // boss023 Bully selects script/sound variant from actor.vars[2].
    if (ai_id == kBullyAiId) {
        if (var2 == kBullyVar3)
            return MakeEnemy(kScriptsBoss023Var3, kSnd600Only, false, BossEnemyInitKind::Boss023Variant);
        if (var2 == kBullyVar4)
            return MakeEnemy(kScriptsBoss023Default, kSnd601Only, false, BossEnemyInitKind::Boss023Variant);
        return MakeEnemy(kScriptsBoss023Default, kSnd602Only, false, BossEnemyInitKind::Boss023Variant);
    }
    for (const auto& entry : kEnemyTable) {
        if (entry.ai_id == ai_id) return entry.spec;
    }
    return {};
}

} // namespace bof3::detail
