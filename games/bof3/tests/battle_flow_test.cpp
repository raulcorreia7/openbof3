#include <bof3/systems/battle/battle_flow.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using Policy = bof3::BattleFlow;
using bof3::u16;
using bof3::u32;
using bof3::u64;
using bof3::u8;
using bof3::usize;

constexpr u16 kStatusConfused = 1u << 5;
constexpr u16 kStatusPoisoned = 1u << 7;
constexpr u16 kStatusEgg = 1u << 11;
constexpr u16 kStatusLowHp = 1u << 13;
constexpr u16 kStatusKo = 1u << 14;
constexpr u16 kStatusCureMask = 0xBF5Fu;
constexpr u32 kActionQueued = 1u << 0;
constexpr u32 kActionForm = 1u << 1;
constexpr u32 kDamageFormPlaying = 1u << 13;
constexpr u8 kOptionKeepBgm = 1u << 6;
constexpr u8 kResultDefeat = 1u << 0;
constexpr u8 kResultVictory = 1u << 1;
constexpr u8 kResultNoBgm = 1u << 3;

enum class Act : u8 {
    SelectWork,
    EggRestore,
    Cure,
    PaletteFree,
    RestoreQueuedItem,
    AllocEffect,
    ClearQueuedForms,
    StopSequences,
    PlaySequence,
    OpenPanel,
    PlayVictorySe,
    SetDefeatMessage,
    ChooseEnding,
    SetBankLayout,
    LoadArchive,
    RestageScript,
    LoadPartyFamily,
    ReloadAreaArchive,
    SaveMemberStats,
    ResetPanelTasks,
    LoadFieldTextArchive,
    EndHook,
    RestoreBgm,
    ClearEnemies,
    ClearEffects,
    CopyMembers,
    RecoverKo,
};

struct Event {
    Act kind{};
    u64 a{};
    u64 b{};
    u64 c{};
    u64 d{};

    friend constexpr bool operator==(const Event&, const Event&) noexcept = default;
};

struct Member {
    u32 action_flags{};
    u32 damage_flags{};
    u16 status{};
    u16 stats_max_hp{};
    u16 stats_max_ap{};
    u8 stats_willpower{};
    u16 hp{};
    u16 ap{};
    u8 willpower{};
    u8 character_id{};
    u8 character_index{};
    bool in_use{};
    u8 header_mode{};
    u8 script_record{};
    u16 script_pc{};
};

struct SaveCharacter {
    u16 hp{};
    u16 ap{};
    u8 willpower{};
    u8 fatigue{};
    u16 status{};
    u8 party_flags{};
    u32 rebuilds{};
};

struct BgmTrack {
    u8 sep{};
    u8 seq{};
    u16 bank{};
};

struct State {
    u8 phase_mode{};
    u8 phase_step{};
    u8 phase_substep{};
    u8 ui_step{};
    u8 ui_mode{};
    u8 panel_mode{};
    u8 selection{};
    u8 party_count{};
    u8 options{};
    u8 result{};
    u8 event_flags{};
    u8 encounter{};
    u8 action_lock{};
    u8 area_draw_flags{};
    u16 entry_substep{};
    u8 bank_layout{};
    u8 emi_ready{};
    u8 pad_pressed{};
    u8 window_idle{};
    u8 snd_bgm_id{0xFF};
    u8 emi_stream_flags{};
    u8 emi_loaded_index{0x12};
    u8 area_id{24};
    u8 pending_sep{};
    u8 pending_seq{};
    u16 step_counter{};
    u8 selected_work{0xFF};
    bool ending_hook_called{};
    bool end_hook_called{};
    std::array<Member, 3> members{};
    std::array<SaveCharacter, 8> chars{};
    std::array<bool, 3> templates_queued{};
    std::array<BgmTrack, 165> tracks{};
    std::vector<Event> log;
};

struct Reads {
    unsigned emi_ready{};
    unsigned pad_pressed{};
};

void Add(State& s, Act kind, u64 a = 0, u64 b = 0, u64 c = 0, u64 d = 0) {
    s.log.push_back({kind, a, b, c, d});
}

bool SlotBlocked(const State& s, u64 slot) {
    if (slot >= s.members.size()) return true;
    const auto& member = s.members[slot];
    return !member.in_use || (member.status & kStatusKo) != 0u;
}

void ProviderSelectWork(State& s, unsigned index) {
    s.selected_work = static_cast<u8>(index);
    Add(s, Act::SelectWork, index);
}

void ProviderEggRestore(State& s, unsigned index) {
    auto& member = s.members[index];
    member.hp = member.stats_max_hp;
    member.ap = member.stats_max_ap;
    member.willpower = member.stats_willpower;
    Add(s, Act::EggRestore, index);
}

void ProviderCureStatus(State& s, unsigned index, unsigned mask) {
    u16 status = s.members[index].status;
    if ((mask & kStatusKo) != 0u) status &= static_cast<u16>(~kStatusKo);
    if ((mask & kStatusPoisoned) != 0u) status &= static_cast<u16>(~kStatusPoisoned);
    if ((mask & (1u << 0)) != 0u) status &= static_cast<u16>(~(1u << 0));
    if ((mask & (1u << 1)) != 0u) status &= static_cast<u16>(~(1u << 1));
    if ((mask & (1u << 2)) != 0u) status &= static_cast<u16>(~(1u << 2));
    if ((mask & (1u << 6)) != 0u) status &= static_cast<u16>(~(1u << 6));
    if ((mask & (1u << 3)) != 0u) status &= static_cast<u16>(~(1u << 3));
    if ((mask & (1u << 4)) != 0u) status &= static_cast<u16>(~(1u << 4));
    if ((mask & kStatusEgg) != 0u) status &= static_cast<u16>(~kStatusEgg);
    if ((mask & kStatusConfused) != 0u && (status & kStatusConfused) != 0u) {
        status &= static_cast<u16>(~kStatusConfused);
    }
    s.members[index].status = status;
    Add(s, Act::Cure, index, mask);
}

void ProviderPaletteFree(State& s, unsigned index) {
    Add(s, Act::PaletteFree, index);
}

void ProviderRestoreQueuedItem(State& s, unsigned index) {
    Add(s, Act::RestoreQueuedItem, index);
}

void ProviderMarkFormPlaying(State& s, unsigned index) {
    s.members[index].damage_flags |= kDamageFormPlaying;
}

void ProviderClearQueuedForms(State& s) {
    for (bool& queued : s.templates_queued) queued = false;
    Add(s, Act::ClearQueuedForms);
}

void ProviderAllocEffect(State& s, unsigned index, unsigned effect_id) {
    Add(s, Act::AllocEffect, index, effect_id);
}

void ProviderStopSequences(State& s) {
    Add(s, Act::StopSequences);
}

void ProviderPlaySequence(State& s, unsigned slot, unsigned sequence, unsigned volume, unsigned pan) {
    Add(s, Act::PlaySequence, slot, sequence, volume, pan);
}

void ProviderOpenPanel(State& s) {
    Add(s, Act::OpenPanel);
}

void ProviderPlayVictorySe(State& s) {
    Add(s, Act::PlayVictorySe);
}

void ProviderSetDefeatMessage(State& s) {
    Add(s, Act::SetDefeatMessage);
}

void ProviderChooseEnding(State& s) {
    s.ending_hook_called = true;
    Add(s, Act::ChooseEnding);
}

void ProviderSetBankLayout(State& s, unsigned layout) {
    s.bank_layout = static_cast<u8>(layout);
    Add(s, Act::SetBankLayout, layout);
}

void ProviderLoadArchive(State& s, unsigned archive) {
    Add(s, Act::LoadArchive, archive);
}

void ProviderRestageScript(State& s, unsigned index) {
    s.selected_work = static_cast<u8>(index);
    const auto& member = s.members[index];
    Add(s, Act::RestageScript, index, member.script_pc, member.script_record);
}

void ProviderLoadPartyFamily(State& s) {
    Add(s, Act::LoadPartyFamily, s.emi_loaded_index & 0x7Fu);
}

void ProviderReloadAreaArchive(State& s) {
    s.emi_stream_flags |= 0x20u;
    Add(s, Act::ReloadAreaArchive, s.area_id);
}

void ProviderSaveMemberStats(State& s, unsigned index) {
    Add(s, Act::SaveMemberStats, index);
    if (index >= s.members.size()) return;
    auto& member = s.members[index];
    if (!member.in_use) return;
    unsigned rec = member.character_index;
    if (rec >= s.chars.size()) return;
    s.chars[rec].hp = member.hp;
    s.chars[rec].ap = member.ap;
    s.chars[rec].willpower = member.willpower;
    u16 flags = static_cast<u16>(member.status & (kStatusKo | kStatusLowHp | kStatusPoisoned | kStatusConfused));
    member.status = flags;
    s.chars[rec].status = flags;
}

void ProviderResetPanelTasks(State& s) {
    Add(s, Act::ResetPanelTasks);
}

void ProviderLoadFieldTextArchive(State& s) {
    Add(s, Act::LoadFieldTextArchive);
}

void ProviderEndHook(State& s) {
    s.end_hook_called = true;
    Add(s, Act::EndHook);
}

void ProviderRestoreBgm(State& s, unsigned action, unsigned stream_flags) {
    if (action >= s.tracks.size()) return;
    u8 sep = s.tracks[action].sep;
    u8 base = s.emi_stream_flags;
    u8 seq = s.tracks[action].seq;
    u16 bank = s.tracks[action].bank;
    s.pending_sep = sep;
    s.pending_seq = seq;
    s.emi_stream_flags = static_cast<u8>(base | stream_flags);
    s.step_counter = bank;
    Add(s, Act::RestoreBgm, action, stream_flags, bank);
}

void ProviderClearEnemies(State& s) {
    Add(s, Act::ClearEnemies);
}

void ProviderClearEffects(State& s) {
    Add(s, Act::ClearEffects);
}

void ProviderRecoverKo(State& s, unsigned index, unsigned hp, unsigned willpower, unsigned fatigue) {
    Add(s, Act::RecoverKo, index, hp, willpower, fatigue);
    if (index >= s.members.size()) return;
    unsigned rec = s.members[index].character_index;
    if (rec >= s.chars.size()) return;
    s.chars[rec].hp = static_cast<u16>(hp);
    s.chars[rec].willpower = static_cast<u8>(willpower);
    s.chars[rec].fatigue = static_cast<u8>(fatigue);
    s.chars[rec].status &= static_cast<u16>(~kStatusKo);
    s.chars[rec].party_flags &= 0xFBu;
    s.chars[rec].rebuilds += 1u;
}

void ProviderCopyMembers(State& s) {
    Add(s, Act::CopyMembers);
    for (usize i = 0; i < s.party_count && i < s.members.size(); ++i) {
        auto& member = s.members[i];
        unsigned rec = member.character_index;
        if (rec >= s.chars.size()) continue;
        member.hp = s.chars[rec].hp;
        member.ap = s.chars[rec].ap;
        member.willpower = s.chars[rec].willpower;
        member.status = s.chars[rec].status;
    }
}

struct MockBoundary {
    State& s;
    Reads* reads{};

    [[nodiscard]] u64 PartyCount() const noexcept { return s.party_count; }
    [[nodiscard]] u64 Selection() const noexcept { return s.selection; }
    [[nodiscard]] u8 Step() const noexcept { return s.phase_step; }
    [[nodiscard]] u8 Substep() const noexcept { return s.phase_substep; }
    [[nodiscard]] u8 Options() const noexcept { return s.options; }
    [[nodiscard]] u8 Result() const noexcept { return s.result; }
    [[nodiscard]] bool EncounterRandom() const noexcept { return s.encounter == 0u; }
    [[nodiscard]] bool EmiReady() const noexcept {
        if (reads) reads->emi_ready += 1u;
        return s.emi_ready != 0u;
    }
    [[nodiscard]] bool PadPressed() const noexcept {
        if (reads) reads->pad_pressed += 1u;
        return s.pad_pressed != 0u;
    }
    [[nodiscard]] bool WindowEffectIdle() const noexcept { return s.window_idle != 0u; }
    [[nodiscard]] bool SlotBlocked(u64 slot) const noexcept { return ::SlotBlocked(s, slot); }
    [[nodiscard]] bool DragonFormAction(u64 index) const noexcept {
        if (index >= s.members.size()) return false;
        const u32 flags = s.members[index].action_flags;
        return (flags & (kActionQueued | kActionForm)) != 0u;
    }
    [[nodiscard]] bool FormEffectPlaying(u64 index) const noexcept {
        return index < s.members.size() && (s.members[index].damage_flags & kDamageFormPlaying) != 0u;
    }
    [[nodiscard]] bool MemberInUse(u64 index) const noexcept {
        return index < s.members.size() && s.members[index].in_use;
    }
    [[nodiscard]] u16 MemberStatus(u64 index) const noexcept {
        return index < s.members.size() ? s.members[index].status : 0u;
    }
    [[nodiscard]] u64 CharacterId(u64 index) const noexcept {
        return index < s.members.size() ? s.members[index].character_id : 0u;
    }
    [[nodiscard]] u32 SavedFatigue(u64 index) const noexcept {
        if (index >= s.members.size()) return 0u;
        unsigned rec = s.members[index].character_index;
        return rec < s.chars.size() ? s.chars[rec].fatigue : 0u;
    }
    [[nodiscard]] u8 SndBgmId() const noexcept { return s.snd_bgm_id; }

    void SetSelection(u64 value) noexcept { s.selection = static_cast<u8>(value); }
    void SetStep(u8 value) noexcept { s.phase_step = value; }
    void SetSubstep(u8 value) noexcept { s.phase_substep = value; }
    void SetResult(u8 value) noexcept { s.result = value; }
    void SetPanelMode(u32 value) noexcept { s.panel_mode = static_cast<u8>(value); }
    void SetUiMode(u32 value) noexcept { s.ui_mode = static_cast<u8>(value); }
    void SetAreaDrawFlags(u32 value) noexcept { s.area_draw_flags = static_cast<u8>(value); }
    void SetEventFlags(u32 value) noexcept { s.event_flags = static_cast<u8>(value); }
    void SetPhaseUi(u8 mode, u8 step) noexcept {
        s.phase_mode = mode;
        s.phase_step = step;
        s.phase_substep = 0u;
        s.ui_step = 0u;
    }
    void IncrementEntrySubstep() noexcept { s.entry_substep = static_cast<u16>(s.entry_substep + 1u); }
    void ClearActionLock() noexcept { s.action_lock = 0u; }
    void ClearQueuedForms() noexcept { ProviderClearQueuedForms(s); }
    void AllocBattlerEffect(u64 index, u8 effect_id) noexcept {
        ProviderAllocEffect(s, static_cast<unsigned>(index), effect_id);
    }
    void MarkFormEffectPlaying(u64 index) noexcept { ProviderMarkFormPlaying(s, static_cast<unsigned>(index)); }
    void SelectPartyWork(u64 index) noexcept { ProviderSelectWork(s, static_cast<unsigned>(index)); }
    void EggRestore(u64 index) noexcept { ProviderEggRestore(s, static_cast<unsigned>(index)); }
    void CureStatus(u64 index, u16 mask) noexcept { ProviderCureStatus(s, static_cast<unsigned>(index), mask); }
    void PaletteFree(u64 index) noexcept { ProviderPaletteFree(s, static_cast<unsigned>(index)); }
    void RestoreQueuedItem(u64 index) noexcept { ProviderRestoreQueuedItem(s, static_cast<unsigned>(index)); }
    void SetMemberMode(u64 index, u32 mode) noexcept {
        if (index < s.members.size()) s.members[index].header_mode = static_cast<u8>(mode);
    }
    void StopAllSequences() noexcept { ProviderStopSequences(s); }
    void PlaySequence(u32 slot, u32 sequence, u32 volume, u32 pan) noexcept {
        ProviderPlaySequence(s, slot, sequence, volume, pan);
    }
    void OpenPanel() noexcept { ProviderOpenPanel(s); }
    void PlayVictorySe() noexcept { ProviderPlayVictorySe(s); }
    void SetDefeatMessage() noexcept { ProviderSetDefeatMessage(s); }
    void ChooseEnding() noexcept { ProviderChooseEnding(s); }
    void SetBankLayout(u32 layout) noexcept { ProviderSetBankLayout(s, layout); }
    void LoadResultArchive(Policy::Archive archive) noexcept {
        if (archive == Policy::Archive::BattleEnd) ProviderLoadArchive(s, 1u);
        if (archive == Policy::Archive::BattleOverlay) ProviderLoadArchive(s, 2u);
    }
    void RestagePartyScript(u64 index) noexcept { ProviderRestageScript(s, static_cast<unsigned>(index)); }
    void LoadPartyFamily() noexcept { ProviderLoadPartyFamily(s); }
    void ReloadAreaArchive() noexcept { ProviderReloadAreaArchive(s); }
    void SaveMemberStats(u32 index) noexcept { ProviderSaveMemberStats(s, index); }
    void ResetPanelTasks() noexcept { ProviderResetPanelTasks(s); }
    void LoadFieldTextArchive() noexcept { ProviderLoadFieldTextArchive(s); }
    void EndHook() noexcept { ProviderEndHook(s); }
    void RestoreBgm(u8 action, u8 stream_flags) noexcept { ProviderRestoreBgm(s, action, stream_flags); }
    void ClearEnemyBattlers() noexcept { ProviderClearEnemies(s); }
    void ClearEffectSlots() noexcept { ProviderClearEffects(s); }
    void RecoverKoMember(u64 index, u32 hp, u32 willpower, u32 fatigue) noexcept {
        ProviderRecoverKo(s, static_cast<unsigned>(index), hp, willpower, fatigue);
    }
    void CopyCharactersToMembers() noexcept { ProviderCopyMembers(s); }
};

void CheckSame(const State& actual, const State& expected) {
    CHECK(actual.phase_mode == expected.phase_mode);
    CHECK(actual.phase_step == expected.phase_step);
    CHECK(actual.phase_substep == expected.phase_substep);
    CHECK(actual.ui_step == expected.ui_step);
    CHECK(actual.ui_mode == expected.ui_mode);
    CHECK(actual.panel_mode == expected.panel_mode);
    CHECK(actual.selection == expected.selection);
    CHECK(actual.party_count == expected.party_count);
    CHECK(actual.options == expected.options);
    CHECK(actual.result == expected.result);
    CHECK(actual.event_flags == expected.event_flags);
    CHECK(actual.encounter == expected.encounter);
    CHECK(actual.action_lock == expected.action_lock);
    CHECK(actual.area_draw_flags == expected.area_draw_flags);
    CHECK(actual.entry_substep == expected.entry_substep);
    CHECK(actual.bank_layout == expected.bank_layout);
    CHECK(actual.emi_ready == expected.emi_ready);
    CHECK(actual.pad_pressed == expected.pad_pressed);
    CHECK(actual.window_idle == expected.window_idle);
    CHECK(actual.snd_bgm_id == expected.snd_bgm_id);
    CHECK(actual.emi_stream_flags == expected.emi_stream_flags);
    CHECK(actual.emi_loaded_index == expected.emi_loaded_index);
    CHECK(actual.area_id == expected.area_id);
    CHECK(actual.pending_sep == expected.pending_sep);
    CHECK(actual.pending_seq == expected.pending_seq);
    CHECK(actual.step_counter == expected.step_counter);
    CHECK(actual.selected_work == expected.selected_work);
    CHECK(actual.ending_hook_called == expected.ending_hook_called);
    CHECK(actual.end_hook_called == expected.end_hook_called);
    CHECK(actual.templates_queued == expected.templates_queued);
    CHECK(actual.members.size() == expected.members.size());
    for (usize i = 0; i < actual.members.size(); ++i) {
        const auto& left = actual.members[i];
        const auto& right = expected.members[i];
        CHECK(left.action_flags == right.action_flags);
        CHECK(left.damage_flags == right.damage_flags);
        CHECK(left.status == right.status);
        CHECK(left.stats_max_hp == right.stats_max_hp);
        CHECK(left.stats_max_ap == right.stats_max_ap);
        CHECK(left.stats_willpower == right.stats_willpower);
        CHECK(left.hp == right.hp);
        CHECK(left.ap == right.ap);
        CHECK(left.willpower == right.willpower);
        CHECK(left.character_id == right.character_id);
        CHECK(left.character_index == right.character_index);
        CHECK(left.in_use == right.in_use);
        CHECK(left.header_mode == right.header_mode);
        CHECK(left.script_record == right.script_record);
        CHECK(left.script_pc == right.script_pc);
    }
    CHECK(actual.chars.size() == expected.chars.size());
    for (usize i = 0; i < actual.chars.size(); ++i) {
        const auto& left = actual.chars[i];
        const auto& right = expected.chars[i];
        CHECK(left.hp == right.hp);
        CHECK(left.ap == right.ap);
        CHECK(left.willpower == right.willpower);
        CHECK(left.fatigue == right.fatigue);
        CHECK(left.status == right.status);
        CHECK(left.party_flags == right.party_flags);
        CHECK(left.rebuilds == right.rebuilds);
    }
    REQUIRE(actual.log.size() == expected.log.size());
    for (usize i = 0; i < actual.log.size(); ++i) {
        const auto& left = actual.log[i];
        const auto& right = expected.log[i];
        CHECK(left.kind == right.kind);
        CHECK(left.a == right.a);
        CHECK(left.b == right.b);
        CHECK(left.c == right.c);
        CHECK(left.d == right.d);
    }
}

State BaseState() {
    State s{};
    s.phase_step = 0u;
    s.phase_substep = 1u;
    s.party_count = 3u;
    s.selection = 0u;
    s.emi_ready = 1u;
    s.pad_pressed = 0u;
    s.window_idle = 1u;
    s.area_id = 24u;
    s.emi_loaded_index = 0x12u;
    s.emi_stream_flags = 0x20u;
    s.snd_bgm_id = 0xFFu;
    for (usize i = 0; i < s.members.size(); ++i) {
        auto& m = s.members[i];
        m.character_id = static_cast<u8>(i);
        m.character_index = static_cast<u8>(i);
        m.in_use = true;
        m.stats_max_hp = static_cast<u16>(100u + i);
        m.stats_max_ap = static_cast<u16>(50u + i);
        m.stats_willpower = static_cast<u8>(20u + i);
        m.hp = static_cast<u16>(70u + i);
        m.ap = static_cast<u16>(30u + i);
        m.willpower = static_cast<u8>(10u + i);
        m.script_record = static_cast<u8>(0xA0u + i);
        m.script_pc = static_cast<u16>(0x1234u + i);
        s.chars[i].hp = m.hp;
        s.chars[i].ap = m.ap;
        s.chars[i].willpower = m.willpower;
        s.chars[i].fatigue = static_cast<u8>(i + 1u);
        s.chars[i].status = m.status;
        s.chars[i].party_flags = 0xFFu;
    }
    for (usize i = 0; i < s.tracks.size(); ++i) {
        s.tracks[i].sep = static_cast<u8>(i & 0x7Fu);
        s.tracks[i].seq = static_cast<u8>((i + 1u) & 0x7Fu);
        s.tracks[i].bank = static_cast<u16>(0x200u + i);
    }
    return s;
}

void ReferenceFormEndBegin(State& s) {
    u8 count = s.phase_substep;
    s.panel_mode = 0u;
    s.selection = 0u;
    s.phase_substep = static_cast<u8>(count + 1u);
}

void ReferenceFormEndSpawn(State& s) {
    if (s.selection < s.party_count) {
        do {
            if (!SlotBlocked(s, s.selection)) {
                auto& member = s.members[s.selection];
                if ((member.action_flags & kActionQueued) != 0u || (member.action_flags & kActionForm) != 0u) {
                    ProviderMarkFormPlaying(s, s.selection);
                    if (member.character_id == 4u) {
                        ProviderAllocEffect(s, s.selection, 11u);
                    } else {
                        ProviderClearQueuedForms(s);
                        ProviderAllocEffect(s, s.selection, 12u);
                    }
                    s.selection = static_cast<u8>(s.selection + 1u);
                    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
                    return;
                }
            }
            s.selection = static_cast<u8>(s.selection + 1u);
        } while (s.selection < s.party_count);
    }
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceLoadEndOverlay(State& s) {
    u8 i = 0u;
    if (s.party_count != 0u) {
        do {
            if ((s.members[i].damage_flags & kDamageFormPlaying) != 0u) return;
            i += 1u;
        } while (i < s.party_count);
    }
    if (s.selection != s.party_count) {
        s.phase_substep = static_cast<u8>(s.phase_substep - 1u);
        return;
    }
    if ((s.result & kResultDefeat) == 0u) {
        i = 0u;
        if (i < s.selection) {
            do {
                ProviderSelectWork(s, i);
                if ((s.members[i].status & kStatusEgg) != 0u) {
                    ProviderEggRestore(s, i);
                    ProviderCureStatus(s, i, static_cast<unsigned>(s.members[i].status & static_cast<u16>(~kStatusKo)));
                }
                ProviderCureStatus(s, i, static_cast<unsigned>(s.members[i].status & kStatusCureMask));
                ProviderPaletteFree(s, i);
                ProviderRestoreQueuedItem(s, i);
                i += 1u;
            } while (i < s.party_count);
        }
        s.action_lock = 0u;
    }
    if (s.encounter == 0u) {
        u8 flags = s.result;
        if ((flags & 0x1u) != 0u) s.phase_step = 2u;
        if ((flags & kResultVictory) != 0u) s.phase_step = 1u;
    }
    ProviderChooseEnding(s);
    ProviderSetBankLayout(s, 0u);
    if (s.phase_step == 1u) ProviderLoadArchive(s, 1u);
    if (s.phase_step == 2u) ProviderLoadArchive(s, 2u);
    s.phase_substep = 0u;
}

void ReferenceResultVictoryStart(State& s) {
    for (usize i = 0; i < 3; ++i) {
        if (s.members[i].in_use) s.members[i].header_mode = 2u;
    }
    if ((s.options & kOptionKeepBgm) == 0u) {
        ProviderStopSequences(s);
        ProviderPlaySequence(s, 0u, 1u, 0x64u, 0x64u);
    }
    ProviderOpenPanel(s);
    ProviderPlayVictorySe(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceResultVictoryWait(State& s) {
    if (s.emi_ready != 0u && s.pad_pressed != 0u) s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceResultDefeatStart(State& s) {
    if ((s.options & kOptionKeepBgm) == 0u) {
        ProviderStopSequences(s);
        ProviderPlaySequence(s, 0u, 2u, 0x64u, 0x64u);
    }
    ProviderOpenPanel(s);
    ProviderSetDefeatMessage(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceResultDefeatWait(State& s) {
    if (s.emi_ready != 0u) s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceReloadPartySprites(State& s) {
    u8 i = 0u;
    if (s.party_count != 0u) {
        do {
            if ((s.members[i].damage_flags & kDamageFormPlaying) != 0u) return;
            i += 1u;
        } while (i < s.party_count);
    }
    if (s.selection != s.party_count) {
        s.phase_substep = static_cast<u8>(s.phase_substep - 1u);
        return;
    }
    ProviderSetBankLayout(s, 0u);
    i = 0u;
    if (s.party_count != 0u) {
        do {
            ProviderCureStatus(s, i, static_cast<unsigned>(s.members[i].status & kStatusCureMask));
            ProviderPaletteFree(s, i);
            i += 1u;
        } while (i < s.party_count);
    }
    for (i = 0u; i < s.party_count; i += 1u) {
        if (s.members[i].in_use) ProviderRestageScript(s, i);
    }
    ProviderLoadPartyFamily(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceReloadAreaAudio(State& s) {
    if (s.emi_ready != 0u) {
        ProviderReloadAreaArchive(s);
        s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
    }
}

void ReferenceWaitAreaReload(State& s) {
    if (s.emi_ready != 0u) {
        s.phase_step = 4u;
        s.phase_substep = 0u;
    }
}

void ReferenceReloadFieldText(State& s) {
    ProviderSaveMemberStats(s, 0u);
    ProviderSaveMemberStats(s, 1u);
    ProviderSaveMemberStats(s, 2u);
    ProviderResetPanelTasks(s);
    ProviderLoadFieldTextArchive(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void ReferenceReloadMusicBank(State& s) {
    if (s.emi_ready != 0u) {
        ProviderEndHook(s);
        if ((s.options & kOptionKeepBgm) == 0u) {
            ProviderStopSequences(s);
            u32 action = s.snd_bgm_id;
            if (action != 0xFFu) {
                u8 flag = s.result;
                u8 stream_flags = (flag & 0x10u) != 0u ? 0x60u : 0x20u;
                ProviderRestoreBgm(s, action, stream_flags);
            } else {
                s.result |= kResultNoBgm;
            }
        }
        s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
    }
}

void ReferenceWriteBackParty(State& s) {
    ProviderClearEnemies(s);
    ProviderClearEffects(s);
    u32 i = 0u;
    if (s.party_count != 0u) {
        do {
            u32 index = i & 0xFFu;
            if ((s.members[index].status & kStatusKo) != 0u) {
                unsigned rec = s.members[index].character_index;
                u8 value = s.chars[rec].fatigue;
                u32 fatigue = value < 5u ? static_cast<u32>(value + 1u) : static_cast<u32>(value);
                ProviderRecoverKo(s, index, 1u, 1u, fatigue);
            }
            i += 1u;
        } while ((i & 0xFFu) < s.party_count);
    }
    ProviderCopyMembers(s);
    u16 count = s.entry_substep;
    s.event_flags = 0u;
    s.phase_mode = 0u;
    s.phase_step = 0u;
    s.phase_substep = 0u;
    s.ui_step = 0u;
    s.ui_mode = 0u;
    s.entry_substep = static_cast<u16>(count + 1u);
}

void ReferenceResultWaitWindow(State& s) {
    if (s.window_idle != 0u) {
        u8 steps = s.phase_substep;
        s.area_draw_flags = 0u;
        s.phase_substep = static_cast<u8>(steps - 1u);
    }
}

void RunCheck(State state, void (*reference)(State&), auto&& apply) {
    State expected = state;
    MockBoundary boundary{state, nullptr};
    Policy policy{};
    apply(policy, boundary);
    reference(expected);
    CheckSame(state, expected);
}

TEST_CASE("BattleFlow exposes pinned masks, values and callback validation") {
    Policy policy{};
    REQUIRE(policy.Valid());
    CHECK(Policy::kStatusConfused == kStatusConfused);
    CHECK(Policy::kStatusPoisoned == kStatusPoisoned);
    CHECK(Policy::kStatusEgg == kStatusEgg);
    CHECK(Policy::kStatusKo == kStatusKo);
    CHECK(Policy::kStatusCureMask == kStatusCureMask);
    CHECK(Policy::kOptionKeepBgm == kOptionKeepBgm);
    CHECK(Policy::kResultDefeat == kResultDefeat);
    CHECK(Policy::kResultVictory == kResultVictory);
    CHECK(Policy::kResultNoBgm == kResultNoBgm);
    CHECK(Policy::kResultMusicFlag == 0x10u);
    CHECK(Policy::kModeEntrance == 0u);
    CHECK(Policy::kPartySlots == 3u);
    CHECK(Policy::kCharacterRei == 4u);
    CHECK(Policy::kNoBgmTrack == 0xFFu);
    CHECK(policy.ko_hp == 1u);
    CHECK(policy.ko_willpower == 1u);
    CHECK(policy.ko_fatigue_limit == 5u);

    policy.form_effect = nullptr;
    CHECK_FALSE(policy.Valid());
    policy = Policy{};
    policy.result_step = nullptr;
    CHECK_FALSE(policy.Valid());
    policy = Policy{};
    policy.result_archive = nullptr;
    CHECK_FALSE(policy.Valid());
    policy = Policy{};
    policy.bgm_stream_flags = nullptr;
    CHECK_FALSE(policy.Valid());
}

TEST_CASE("BattleFlow form end begin and spawn match the pinned handlers") {
    for (u8 substep : {u8{0}, u8{1}, u8{0xFE}, u8{0xFF}}) {
        State s = BaseState();
        s.phase_substep = substep;
        s.panel_mode = 9u;
        s.selection = 2u;
        RunCheck(s, ReferenceFormEndBegin, [](const Policy& p, MockBoundary& b) { p.FormEndBegin(b); });
    }

    for (u8 start = 0u; start < 4u; ++start) {
        for (u8 count = 0u; count <= 3u; ++count) {
            for (u32 action : {u32{0}, kActionQueued, kActionForm, kActionQueued | kActionForm}) {
                for (bool blocked : {false, true}) {
                    for (u64 character : {u64{0}, u64{4}, u64{7}}) {
                        State s = BaseState();
                        s.party_count = count;
                        s.selection = start;
                        s.phase_substep = 0xFEu;
                        s.members[0].action_flags = action;
                        s.members[0].character_id = static_cast<u8>(character);
                        s.members[0].in_use = !blocked;
                        s.members[0].status = blocked ? kStatusKo : 0u;
                        s.members[1].action_flags = kActionQueued;
                        s.members[2].action_flags = kActionForm;
                        s.templates_queued = {true, true, true};
                        RunCheck(s, ReferenceFormEndSpawn, [](const Policy& p, MockBoundary& b) { p.FormEndSpawn(b); });
                    }
                }
            }
        }
    }
}

TEST_CASE("BattleFlow load end overlay matches the pinned handler") {
    for (bool playing : {false, true}) {
        for (u8 selection : {u8{0}, u8{1}, u8{2}, u8{3}}) {
            for (u8 result : {u8{0}, kResultDefeat, kResultVictory, u8{kResultDefeat | kResultVictory},
                              u8{kResultVictory | kResultNoBgm}}) {
                for (u8 encounter : {u8{0}, u8{4}}) {
                    for (u16 status0 : {u16{0}, kStatusEgg, u16{kStatusPoisoned | kStatusConfused | kStatusEgg},
                                        u16{kStatusKo | kStatusEgg | kStatusConfused}}) {
                        State s = BaseState();
                        s.selection = selection;
                        s.result = result;
                        s.encounter = encounter;
                        s.action_lock = 7u;
                        s.phase_step = 0u;
                        s.phase_substep = 2u;
                        s.members[0].status = status0;
                        s.members[0].damage_flags = playing ? kDamageFormPlaying : 0u;
                        s.members[1].status = kStatusConfused | kStatusEgg;
                        s.members[2].status = kStatusPoisoned | (1u << 8);
                        RunCheck(s, ReferenceLoadEndOverlay,
                                 [](const Policy& p, MockBoundary& b) { p.LoadEndOverlay(b); });
                    }
                }
            }
        }
    }
}

TEST_CASE("BattleFlow victory and defeat overlays match the pinned handlers") {
    for (u8 options : {u8{0}, kOptionKeepBgm}) {
        for (bool in0 : {false, true}) {
            State s = BaseState();
            s.options = options;
            s.phase_substep = 0u;
            s.members[0].in_use = in0;
            s.members[1].in_use = false;
            s.members[2].in_use = true;
            RunCheck(s, ReferenceResultVictoryStart, [](const Policy& p, MockBoundary& b) { p.ResultVictoryStart(b); });
        }
        State d = BaseState();
        d.options = options;
        d.phase_substep = 1u;
        RunCheck(d, ReferenceResultDefeatStart, [](const Policy& p, MockBoundary& b) { p.ResultDefeatStart(b); });
    }

    for (u8 emi : {u8{0}, u8{1}}) {
        for (u8 pressed : {u8{0}, u8{1}}) {
            State v = BaseState();
            v.emi_ready = emi;
            v.pad_pressed = pressed;
            v.phase_substep = 1u;
            RunCheck(v, ReferenceResultVictoryWait, [](const Policy& p, MockBoundary& b) { p.ResultVictoryWait(b); });
            State d = BaseState();
            d.emi_ready = emi;
            d.pad_pressed = pressed;
            d.phase_substep = 1u;
            RunCheck(d, ReferenceResultDefeatWait, [](const Policy& p, MockBoundary& b) { p.ResultDefeatWait(b); });
        }
    }
}

TEST_CASE("BattleFlow victory wait short-circuits on archive readiness") {
    Policy policy{};
    State s = BaseState();
    s.emi_ready = 0u;
    s.pad_pressed = 1u;
    s.phase_substep = 4u;
    Reads reads{};
    MockBoundary boundary{s, &reads};
    policy.ResultVictoryWait(boundary);
    CHECK(s.phase_substep == 4u);
    CHECK(reads.emi_ready == 1u);
    CHECK(reads.pad_pressed == 0u);
}

TEST_CASE("BattleFlow reload steps match the pinned handlers") {
    for (bool playing : {false, true}) {
        for (u8 selection : {u8{2}, u8{3}}) {
            for (bool in0 : {false, true}) {
                State s = BaseState();
                s.selection = selection;
                s.phase_substep = 2u;
                s.members[0].in_use = in0;
                s.members[0].damage_flags = playing ? kDamageFormPlaying : 0u;
                s.members[0].status = kStatusConfused | kStatusEgg | kStatusPoisoned | kStatusKo;
                s.members[1].status = (1u << 8) | kStatusConfused;
                RunCheck(s, ReferenceReloadPartySprites,
                         [](const Policy& p, MockBoundary& b) { p.ReloadPartySprites(b); });
            }
        }
    }

    for (u8 emi : {u8{0}, u8{1}}) {
        State audio = BaseState();
        audio.emi_ready = emi;
        audio.phase_substep = 3u;
        RunCheck(audio, ReferenceReloadAreaAudio, [](const Policy& p, MockBoundary& b) { p.ReloadAreaAudio(b); });

        State wait = BaseState();
        wait.emi_ready = emi;
        wait.phase_step = 3u;
        wait.phase_substep = 4u;
        RunCheck(wait, ReferenceWaitAreaReload, [](const Policy& p, MockBoundary& b) { p.WaitAreaReload(b); });
    }

    State text = BaseState();
    text.phase_substep = 0u;
    text.members[0].status = kStatusKo | kStatusPoisoned | kStatusConfused | kStatusLowHp | kStatusEgg;
    text.members[1].status = kStatusConfused | kStatusPoisoned | kStatusLowHp | (1u << 8);
    text.members[2].in_use = false;
    RunCheck(text, ReferenceReloadFieldText, [](const Policy& p, MockBoundary& b) { p.ReloadFieldText(b); });
}

TEST_CASE("BattleFlow music bank reload matches the pinned handler") {
    for (u8 emi : {u8{0}, u8{1}}) {
        for (u8 options : {u8{0}, kOptionKeepBgm}) {
            for (u8 bgm : {u8{0xFF}, u8{0}, u8{1}, u8{64}}) {
                for (u8 result : {u8{0}, u8{0x10}, u8{kResultVictory | 0x10}}) {
                    State s = BaseState();
                    s.emi_ready = emi;
                    s.options = options;
                    s.snd_bgm_id = bgm;
                    s.result = result;
                    s.emi_stream_flags = 0x80u;
                    s.phase_substep = 1u;
                    RunCheck(s, ReferenceReloadMusicBank,
                             [](const Policy& p, MockBoundary& b) { p.ReloadMusicBank(b); });
                }
            }
        }
    }

    Policy policy;
    policy.bgm_stream_flags = [](u8) noexcept -> u8 { return 0x40u; };
    State custom = BaseState();
    custom.options = 0u;
    custom.snd_bgm_id = 7u;
    custom.result = 0x10u;
    custom.emi_stream_flags = 0x04u;
    MockBoundary boundary{custom, nullptr};
    policy.ReloadMusicBank(boundary);
    CHECK(custom.emi_stream_flags == 0x44u);
    CHECK(custom.pending_sep == 7u);
    CHECK(custom.pending_seq == 8u);
    CHECK(custom.step_counter == 0x207u);
}

TEST_CASE("BattleFlow party writeback and result window match the pinned handlers") {
    for (u8 count : {u8{0}, u8{1}, u8{2}, u8{3}}) {
        for (u8 fatigue0 : {u8{0}, u8{4}, u8{5}, u8{9}}) {
            State s = BaseState();
            s.party_count = count;
            s.entry_substep = 0x1234u;
            s.event_flags = 0xAAu;
            s.phase_mode = 5u;
            s.phase_step = 3u;
            s.phase_substep = 2u;
            s.ui_step = 4u;
            s.ui_mode = 5u;
            s.members[0].status = kStatusKo | kStatusLowHp;
            s.members[0].character_index = 0u;
            s.members[1].status = kStatusKo;
            s.members[1].character_index = 1u;
            s.members[2].status = 0u;
            s.chars[0].fatigue = fatigue0;
            s.chars[0].status = kStatusKo | kStatusPoisoned;
            s.chars[0].party_flags = 0xFFu;
            s.chars[1].fatigue = 3u;
            s.chars[1].status = kStatusKo;
            s.chars[1].party_flags = 0x04u;
            RunCheck(s, ReferenceWriteBackParty, [](const Policy& p, MockBoundary& b) { p.WriteBackParty(b); });
        }
    }

    for (u8 idle : {u8{0}, u8{1}}) {
        for (u8 substep : {u8{0}, u8{1}, u8{2}}) {
            State s = BaseState();
            s.window_idle = idle;
            s.phase_substep = substep;
            s.area_draw_flags = 0x80u;
            RunCheck(s, ReferenceResultWaitWindow, [](const Policy& p, MockBoundary& b) { p.ResultWaitWindow(b); });
        }
    }
}

TEST_CASE("BattleFlow policies can vary field return rules per world") {
    Policy policy;
    policy.form_effect = [](u64 character_id) noexcept -> Policy::FormEffect {
        return {static_cast<u8>(40u + character_id), false};
    };
    policy.result_step = [](u8 result, u8 current_step) noexcept -> u8 {
        return (result & kResultDefeat) != 0u ? 7u : current_step;
    };
    policy.result_archive = [](u8 step) noexcept -> Policy::Archive {
        if (step == 7u) return Policy::Archive::BattleOverlay;
        return Policy::Archive::None;
    };
    policy.ko_hp = 9u;
    policy.ko_willpower = 8u;
    policy.ko_fatigue_limit = 2u;
    REQUIRE(policy.Valid());

    State spawn = BaseState();
    spawn.party_count = 1u;
    spawn.selection = 0u;
    spawn.members[0].action_flags = kActionForm;
    spawn.members[0].character_id = 4u;
    {
        MockBoundary boundary{spawn, nullptr};
        policy.FormEndSpawn(boundary);
    }
    REQUIRE(spawn.log.size() == 1u);
    CHECK(spawn.log[0].kind == Act::AllocEffect);
    CHECK(spawn.log[0].a == 0u);
    CHECK(spawn.log[0].b == 44u);
    CHECK(spawn.selection == 1u);
    CHECK(spawn.phase_substep == 2u);

    State overlay = BaseState();
    overlay.selection = 3u;
    overlay.result = kResultDefeat;
    overlay.encounter = 0u;
    overlay.phase_step = 3u;
    {
        MockBoundary boundary{overlay, nullptr};
        policy.LoadEndOverlay(boundary);
    }
    CHECK(overlay.phase_step == 7u);
    bool loaded_overlay = false;
    for (const auto& event : overlay.log) {
        if (event.kind == Act::LoadArchive && event.a == 2u) loaded_overlay = true;
    }
    CHECK(loaded_overlay);

    State writeback = BaseState();
    writeback.party_count = 1u;
    writeback.members[0].status = kStatusKo;
    writeback.members[0].character_id = 7u;
    writeback.members[0].character_index = 3u;
    writeback.chars[3].fatigue = 2u;
    writeback.chars[3].party_flags = 0xFFu;
    {
        MockBoundary boundary{writeback, nullptr};
        policy.WriteBackParty(boundary);
    }
    CHECK(writeback.chars[3].hp == 9u);
    CHECK(writeback.chars[3].willpower == 8u);
    CHECK(writeback.chars[3].fatigue == 2u);
    CHECK(writeback.chars[3].rebuilds == 1u);
    CHECK(writeback.chars[3].party_flags == 0xFBu);
    CHECK(writeback.chars[0].hp == 70u);
    CHECK(writeback.chars[0].rebuilds == 0u);
}

} // namespace
