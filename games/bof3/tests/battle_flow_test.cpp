#include <bof3/battle_flow.hpp>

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

void add(State& s, Act kind, u64 a = 0, u64 b = 0, u64 c = 0, u64 d = 0) {
    s.log.push_back({kind, a, b, c, d});
}

bool slot_blocked(const State& s, u64 slot) {
    if (slot >= s.members.size()) return true;
    const auto& member = s.members[slot];
    return !member.in_use || (member.status & kStatusKo) != 0u;
}

void provider_select_work(State& s, unsigned index) {
    s.selected_work = static_cast<u8>(index);
    add(s, Act::SelectWork, index);
}

void provider_egg_restore(State& s, unsigned index) {
    auto& member = s.members[index];
    member.hp = member.stats_max_hp;
    member.ap = member.stats_max_ap;
    member.willpower = member.stats_willpower;
    add(s, Act::EggRestore, index);
}

void provider_cure_status(State& s, unsigned index, unsigned mask) {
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
    add(s, Act::Cure, index, mask);
}

void provider_palette_free(State& s, unsigned index) {
    add(s, Act::PaletteFree, index);
}

void provider_restore_queued_item(State& s, unsigned index) {
    add(s, Act::RestoreQueuedItem, index);
}

void provider_mark_form_playing(State& s, unsigned index) {
    s.members[index].damage_flags |= kDamageFormPlaying;
}

void provider_clear_queued_forms(State& s) {
    for (bool& queued : s.templates_queued) queued = false;
    add(s, Act::ClearQueuedForms);
}

void provider_alloc_effect(State& s, unsigned index, unsigned effect_id) {
    add(s, Act::AllocEffect, index, effect_id);
}

void provider_stop_sequences(State& s) {
    add(s, Act::StopSequences);
}

void provider_play_sequence(State& s, unsigned slot, unsigned sequence, unsigned volume, unsigned pan) {
    add(s, Act::PlaySequence, slot, sequence, volume, pan);
}

void provider_open_panel(State& s) {
    add(s, Act::OpenPanel);
}

void provider_play_victory_se(State& s) {
    add(s, Act::PlayVictorySe);
}

void provider_set_defeat_message(State& s) {
    add(s, Act::SetDefeatMessage);
}

void provider_choose_ending(State& s) {
    s.ending_hook_called = true;
    add(s, Act::ChooseEnding);
}

void provider_set_bank_layout(State& s, unsigned layout) {
    s.bank_layout = static_cast<u8>(layout);
    add(s, Act::SetBankLayout, layout);
}

void provider_load_archive(State& s, unsigned archive) {
    add(s, Act::LoadArchive, archive);
}

void provider_restage_script(State& s, unsigned index) {
    s.selected_work = static_cast<u8>(index);
    const auto& member = s.members[index];
    add(s, Act::RestageScript, index, member.script_pc, member.script_record);
}

void provider_load_party_family(State& s) {
    add(s, Act::LoadPartyFamily, s.emi_loaded_index & 0x7Fu);
}

void provider_reload_area_archive(State& s) {
    s.emi_stream_flags |= 0x20u;
    add(s, Act::ReloadAreaArchive, s.area_id);
}

void provider_save_member_stats(State& s, unsigned index) {
    add(s, Act::SaveMemberStats, index);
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

void provider_reset_panel_tasks(State& s) {
    add(s, Act::ResetPanelTasks);
}

void provider_load_field_text_archive(State& s) {
    add(s, Act::LoadFieldTextArchive);
}

void provider_end_hook(State& s) {
    s.end_hook_called = true;
    add(s, Act::EndHook);
}

void provider_restore_bgm(State& s, unsigned action, unsigned stream_flags) {
    if (action >= s.tracks.size()) return;
    u8 sep = s.tracks[action].sep;
    u8 base = s.emi_stream_flags;
    u8 seq = s.tracks[action].seq;
    u16 bank = s.tracks[action].bank;
    s.pending_sep = sep;
    s.pending_seq = seq;
    s.emi_stream_flags = static_cast<u8>(base | stream_flags);
    s.step_counter = bank;
    add(s, Act::RestoreBgm, action, stream_flags, bank);
}

void provider_clear_enemies(State& s) {
    add(s, Act::ClearEnemies);
}

void provider_clear_effects(State& s) {
    add(s, Act::ClearEffects);
}

void provider_recover_ko(State& s, unsigned index, unsigned hp, unsigned willpower, unsigned fatigue) {
    add(s, Act::RecoverKo, index, hp, willpower, fatigue);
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

void provider_copy_members(State& s) {
    add(s, Act::CopyMembers);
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

    [[nodiscard]] u64 party_count() const noexcept { return s.party_count; }
    [[nodiscard]] u64 selection() const noexcept { return s.selection; }
    [[nodiscard]] u8 step() const noexcept { return s.phase_step; }
    [[nodiscard]] u8 substep() const noexcept { return s.phase_substep; }
    [[nodiscard]] u8 options() const noexcept { return s.options; }
    [[nodiscard]] u8 result() const noexcept { return s.result; }
    [[nodiscard]] bool encounter_random() const noexcept { return s.encounter == 0u; }
    [[nodiscard]] bool emi_ready() const noexcept {
        if (reads) reads->emi_ready += 1u;
        return s.emi_ready != 0u;
    }
    [[nodiscard]] bool pad_pressed() const noexcept {
        if (reads) reads->pad_pressed += 1u;
        return s.pad_pressed != 0u;
    }
    [[nodiscard]] bool window_effect_idle() const noexcept { return s.window_idle != 0u; }
    [[nodiscard]] bool slot_blocked(u64 slot) const noexcept { return ::slot_blocked(s, slot); }
    [[nodiscard]] bool dragon_form_action(u64 index) const noexcept {
        if (index >= s.members.size()) return false;
        const u32 flags = s.members[index].action_flags;
        return (flags & (kActionQueued | kActionForm)) != 0u;
    }
    [[nodiscard]] bool form_effect_playing(u64 index) const noexcept {
        return index < s.members.size() && (s.members[index].damage_flags & kDamageFormPlaying) != 0u;
    }
    [[nodiscard]] bool member_in_use(u64 index) const noexcept {
        return index < s.members.size() && s.members[index].in_use;
    }
    [[nodiscard]] u16 member_status(u64 index) const noexcept {
        return index < s.members.size() ? s.members[index].status : 0u;
    }
    [[nodiscard]] u64 character_id(u64 index) const noexcept {
        return index < s.members.size() ? s.members[index].character_id : 0u;
    }
    [[nodiscard]] u32 saved_fatigue(u64 index) const noexcept {
        if (index >= s.members.size()) return 0u;
        unsigned rec = s.members[index].character_index;
        return rec < s.chars.size() ? s.chars[rec].fatigue : 0u;
    }
    [[nodiscard]] u8 snd_bgm_id() const noexcept { return s.snd_bgm_id; }

    void set_selection(u64 value) noexcept { s.selection = static_cast<u8>(value); }
    void set_step(u8 value) noexcept { s.phase_step = value; }
    void set_substep(u8 value) noexcept { s.phase_substep = value; }
    void set_result(u8 value) noexcept { s.result = value; }
    void set_panel_mode(u32 value) noexcept { s.panel_mode = static_cast<u8>(value); }
    void set_ui_mode(u32 value) noexcept { s.ui_mode = static_cast<u8>(value); }
    void set_area_draw_flags(u32 value) noexcept { s.area_draw_flags = static_cast<u8>(value); }
    void set_event_flags(u32 value) noexcept { s.event_flags = static_cast<u8>(value); }
    void set_phase_ui(u8 mode, u8 step) noexcept {
        s.phase_mode = mode;
        s.phase_step = step;
        s.phase_substep = 0u;
        s.ui_step = 0u;
    }
    void increment_entry_substep() noexcept { s.entry_substep = static_cast<u16>(s.entry_substep + 1u); }
    void clear_action_lock() noexcept { s.action_lock = 0u; }
    void clear_queued_forms() noexcept { provider_clear_queued_forms(s); }
    void alloc_battler_effect(u64 index, u8 effect_id) noexcept {
        provider_alloc_effect(s, static_cast<unsigned>(index), effect_id);
    }
    void mark_form_effect_playing(u64 index) noexcept { provider_mark_form_playing(s, static_cast<unsigned>(index)); }
    void select_party_work(u64 index) noexcept { provider_select_work(s, static_cast<unsigned>(index)); }
    void egg_restore(u64 index) noexcept { provider_egg_restore(s, static_cast<unsigned>(index)); }
    void cure_status(u64 index, u16 mask) noexcept { provider_cure_status(s, static_cast<unsigned>(index), mask); }
    void palette_free(u64 index) noexcept { provider_palette_free(s, static_cast<unsigned>(index)); }
    void restore_queued_item(u64 index) noexcept { provider_restore_queued_item(s, static_cast<unsigned>(index)); }
    void set_member_mode(u64 index, u32 mode) noexcept {
        if (index < s.members.size()) s.members[index].header_mode = static_cast<u8>(mode);
    }
    void stop_all_sequences() noexcept { provider_stop_sequences(s); }
    void play_sequence(u32 slot, u32 sequence, u32 volume, u32 pan) noexcept {
        provider_play_sequence(s, slot, sequence, volume, pan);
    }
    void open_panel() noexcept { provider_open_panel(s); }
    void play_victory_se() noexcept { provider_play_victory_se(s); }
    void set_defeat_message() noexcept { provider_set_defeat_message(s); }
    void choose_ending() noexcept { provider_choose_ending(s); }
    void set_bank_layout(u32 layout) noexcept { provider_set_bank_layout(s, layout); }
    void load_result_archive(Policy::Archive archive) noexcept {
        if (archive == Policy::Archive::BattleEnd) provider_load_archive(s, 1u);
        if (archive == Policy::Archive::BattleOverlay) provider_load_archive(s, 2u);
    }
    void restage_party_script(u64 index) noexcept { provider_restage_script(s, static_cast<unsigned>(index)); }
    void load_party_family() noexcept { provider_load_party_family(s); }
    void reload_area_archive() noexcept { provider_reload_area_archive(s); }
    void save_member_stats(u32 index) noexcept { provider_save_member_stats(s, index); }
    void reset_panel_tasks() noexcept { provider_reset_panel_tasks(s); }
    void load_field_text_archive() noexcept { provider_load_field_text_archive(s); }
    void end_hook() noexcept { provider_end_hook(s); }
    void restore_bgm(u8 action, u8 stream_flags) noexcept { provider_restore_bgm(s, action, stream_flags); }
    void clear_enemy_battlers() noexcept { provider_clear_enemies(s); }
    void clear_effect_slots() noexcept { provider_clear_effects(s); }
    void recover_ko_member(u64 index, u32 hp, u32 willpower, u32 fatigue) noexcept {
        provider_recover_ko(s, static_cast<unsigned>(index), hp, willpower, fatigue);
    }
    void copy_characters_to_members() noexcept { provider_copy_members(s); }
};

void check_same(const State& actual, const State& expected) {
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

State base_state() {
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

void reference_form_end_begin(State& s) {
    u8 count = s.phase_substep;
    s.panel_mode = 0u;
    s.selection = 0u;
    s.phase_substep = static_cast<u8>(count + 1u);
}

void reference_form_end_spawn(State& s) {
    if (s.selection < s.party_count) {
        do {
            if (!slot_blocked(s, s.selection)) {
                auto& member = s.members[s.selection];
                if ((member.action_flags & kActionQueued) != 0u || (member.action_flags & kActionForm) != 0u) {
                    provider_mark_form_playing(s, s.selection);
                    if (member.character_id == 4u) {
                        provider_alloc_effect(s, s.selection, 11u);
                    } else {
                        provider_clear_queued_forms(s);
                        provider_alloc_effect(s, s.selection, 12u);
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

void reference_load_end_overlay(State& s) {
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
                provider_select_work(s, i);
                if ((s.members[i].status & kStatusEgg) != 0u) {
                    provider_egg_restore(s, i);
                    provider_cure_status(s, i,
                                         static_cast<unsigned>(s.members[i].status & static_cast<u16>(~kStatusKo)));
                }
                provider_cure_status(s, i, static_cast<unsigned>(s.members[i].status & kStatusCureMask));
                provider_palette_free(s, i);
                provider_restore_queued_item(s, i);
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
    provider_choose_ending(s);
    provider_set_bank_layout(s, 0u);
    if (s.phase_step == 1u) provider_load_archive(s, 1u);
    if (s.phase_step == 2u) provider_load_archive(s, 2u);
    s.phase_substep = 0u;
}

void reference_result_victory_start(State& s) {
    for (usize i = 0; i < 3; ++i) {
        if (s.members[i].in_use) s.members[i].header_mode = 2u;
    }
    if ((s.options & kOptionKeepBgm) == 0u) {
        provider_stop_sequences(s);
        provider_play_sequence(s, 0u, 1u, 0x64u, 0x64u);
    }
    provider_open_panel(s);
    provider_play_victory_se(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_result_victory_wait(State& s) {
    if (s.emi_ready != 0u && s.pad_pressed != 0u) s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_result_defeat_start(State& s) {
    if ((s.options & kOptionKeepBgm) == 0u) {
        provider_stop_sequences(s);
        provider_play_sequence(s, 0u, 2u, 0x64u, 0x64u);
    }
    provider_open_panel(s);
    provider_set_defeat_message(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_result_defeat_wait(State& s) {
    if (s.emi_ready != 0u) s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_reload_party_sprites(State& s) {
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
    provider_set_bank_layout(s, 0u);
    i = 0u;
    if (s.party_count != 0u) {
        do {
            provider_cure_status(s, i, static_cast<unsigned>(s.members[i].status & kStatusCureMask));
            provider_palette_free(s, i);
            i += 1u;
        } while (i < s.party_count);
    }
    for (i = 0u; i < s.party_count; i += 1u) {
        if (s.members[i].in_use) provider_restage_script(s, i);
    }
    provider_load_party_family(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_reload_area_audio(State& s) {
    if (s.emi_ready != 0u) {
        provider_reload_area_archive(s);
        s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
    }
}

void reference_wait_area_reload(State& s) {
    if (s.emi_ready != 0u) {
        s.phase_step = 4u;
        s.phase_substep = 0u;
    }
}

void reference_reload_field_text(State& s) {
    provider_save_member_stats(s, 0u);
    provider_save_member_stats(s, 1u);
    provider_save_member_stats(s, 2u);
    provider_reset_panel_tasks(s);
    provider_load_field_text_archive(s);
    s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
}

void reference_reload_music_bank(State& s) {
    if (s.emi_ready != 0u) {
        provider_end_hook(s);
        if ((s.options & kOptionKeepBgm) == 0u) {
            provider_stop_sequences(s);
            u32 action = s.snd_bgm_id;
            if (action != 0xFFu) {
                u8 flag = s.result;
                u8 stream_flags = (flag & 0x10u) != 0u ? 0x60u : 0x20u;
                provider_restore_bgm(s, action, stream_flags);
            } else {
                s.result |= kResultNoBgm;
            }
        }
        s.phase_substep = static_cast<u8>(s.phase_substep + 1u);
    }
}

void reference_write_back_party(State& s) {
    provider_clear_enemies(s);
    provider_clear_effects(s);
    u32 i = 0u;
    if (s.party_count != 0u) {
        do {
            u32 index = i & 0xFFu;
            if ((s.members[index].status & kStatusKo) != 0u) {
                unsigned rec = s.members[index].character_index;
                u8 value = s.chars[rec].fatigue;
                u32 fatigue = value < 5u ? static_cast<u32>(value + 1u) : static_cast<u32>(value);
                provider_recover_ko(s, index, 1u, 1u, fatigue);
            }
            i += 1u;
        } while ((i & 0xFFu) < s.party_count);
    }
    provider_copy_members(s);
    u16 count = s.entry_substep;
    s.event_flags = 0u;
    s.phase_mode = 0u;
    s.phase_step = 0u;
    s.phase_substep = 0u;
    s.ui_step = 0u;
    s.ui_mode = 0u;
    s.entry_substep = static_cast<u16>(count + 1u);
}

void reference_result_wait_window(State& s) {
    if (s.window_idle != 0u) {
        u8 steps = s.phase_substep;
        s.area_draw_flags = 0u;
        s.phase_substep = static_cast<u8>(steps - 1u);
    }
}

void run_check(State state, void (*reference)(State&), auto&& apply) {
    State expected = state;
    MockBoundary boundary{state, nullptr};
    Policy policy{};
    apply(policy, boundary);
    reference(expected);
    check_same(state, expected);
}

TEST_CASE("BattleFlow exposes pinned masks, values and callback validation") {
    Policy policy{};
    REQUIRE(policy.valid());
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
    CHECK_FALSE(policy.valid());
    policy = Policy{};
    policy.result_step = nullptr;
    CHECK_FALSE(policy.valid());
    policy = Policy{};
    policy.result_archive = nullptr;
    CHECK_FALSE(policy.valid());
    policy = Policy{};
    policy.bgm_stream_flags = nullptr;
    CHECK_FALSE(policy.valid());
}

TEST_CASE("BattleFlow form end begin and spawn match the pinned handlers") {
    for (u8 substep : {u8{0}, u8{1}, u8{0xFE}, u8{0xFF}}) {
        State s = base_state();
        s.phase_substep = substep;
        s.panel_mode = 9u;
        s.selection = 2u;
        run_check(s, reference_form_end_begin, [](const Policy& p, MockBoundary& b) { p.form_end_begin(b); });
    }

    for (u8 start = 0u; start < 4u; ++start) {
        for (u8 count = 0u; count <= 3u; ++count) {
            for (u32 action : {u32{0}, kActionQueued, kActionForm, kActionQueued | kActionForm}) {
                for (bool blocked : {false, true}) {
                    for (u64 character : {u64{0}, u64{4}, u64{7}}) {
                        State s = base_state();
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
                        run_check(s, reference_form_end_spawn,
                                  [](const Policy& p, MockBoundary& b) { p.form_end_spawn(b); });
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
                        State s = base_state();
                        s.selection = selection;
                        s.result = result;
                        s.encounter = encounter;
                        s.action_lock = 7u;
                        s.phase_step = 0u;
                        s.phase_substep = 2u;
                        s.members[0].status = static_cast<u16>(status0);
                        s.members[0].damage_flags = playing ? kDamageFormPlaying : 0u;
                        s.members[1].status = kStatusConfused | kStatusEgg;
                        s.members[2].status = kStatusPoisoned | (1u << 8);
                        run_check(s, reference_load_end_overlay,
                                  [](const Policy& p, MockBoundary& b) { p.load_end_overlay(b); });
                    }
                }
            }
        }
    }
}

TEST_CASE("BattleFlow victory and defeat overlays match the pinned handlers") {
    for (u8 options : {u8{0}, kOptionKeepBgm}) {
        for (bool in0 : {false, true}) {
            State s = base_state();
            s.options = options;
            s.phase_substep = 0u;
            s.members[0].in_use = in0;
            s.members[1].in_use = false;
            s.members[2].in_use = true;
            run_check(s, reference_result_victory_start,
                      [](const Policy& p, MockBoundary& b) { p.result_victory_start(b); });
        }
        State d = base_state();
        d.options = options;
        d.phase_substep = 1u;
        run_check(d, reference_result_defeat_start, [](const Policy& p, MockBoundary& b) { p.result_defeat_start(b); });
    }

    for (u8 emi : {u8{0}, u8{1}}) {
        for (u8 pressed : {u8{0}, u8{1}}) {
            State v = base_state();
            v.emi_ready = emi;
            v.pad_pressed = pressed;
            v.phase_substep = 1u;
            run_check(v, reference_result_victory_wait,
                      [](const Policy& p, MockBoundary& b) { p.result_victory_wait(b); });
            State d = base_state();
            d.emi_ready = emi;
            d.pad_pressed = pressed;
            d.phase_substep = 1u;
            run_check(d, reference_result_defeat_wait,
                      [](const Policy& p, MockBoundary& b) { p.result_defeat_wait(b); });
        }
    }
}

TEST_CASE("BattleFlow victory wait short-circuits on archive readiness") {
    Policy policy{};
    State s = base_state();
    s.emi_ready = 0u;
    s.pad_pressed = 1u;
    s.phase_substep = 4u;
    Reads reads{};
    MockBoundary boundary{s, &reads};
    policy.result_victory_wait(boundary);
    CHECK(s.phase_substep == 4u);
    CHECK(reads.emi_ready == 1u);
    CHECK(reads.pad_pressed == 0u);
}

TEST_CASE("BattleFlow reload steps match the pinned handlers") {
    for (bool playing : {false, true}) {
        for (u8 selection : {u8{2}, u8{3}}) {
            for (bool in0 : {false, true}) {
                State s = base_state();
                s.selection = selection;
                s.phase_substep = 2u;
                s.members[0].in_use = in0;
                s.members[0].damage_flags = playing ? kDamageFormPlaying : 0u;
                s.members[0].status = kStatusConfused | kStatusEgg | kStatusPoisoned | kStatusKo;
                s.members[1].status = (1u << 8) | kStatusConfused;
                run_check(s, reference_reload_party_sprites,
                          [](const Policy& p, MockBoundary& b) { p.reload_party_sprites(b); });
            }
        }
    }

    for (u8 emi : {u8{0}, u8{1}}) {
        State audio = base_state();
        audio.emi_ready = emi;
        audio.phase_substep = 3u;
        run_check(audio, reference_reload_area_audio, [](const Policy& p, MockBoundary& b) { p.reload_area_audio(b); });

        State wait = base_state();
        wait.emi_ready = emi;
        wait.phase_step = 3u;
        wait.phase_substep = 4u;
        run_check(wait, reference_wait_area_reload, [](const Policy& p, MockBoundary& b) { p.wait_area_reload(b); });
    }

    State text = base_state();
    text.phase_substep = 0u;
    text.members[0].status = kStatusKo | kStatusPoisoned | kStatusConfused | kStatusLowHp | kStatusEgg;
    text.members[1].status = kStatusConfused | kStatusPoisoned | kStatusLowHp | (1u << 8);
    text.members[2].in_use = false;
    run_check(text, reference_reload_field_text, [](const Policy& p, MockBoundary& b) { p.reload_field_text(b); });
}

TEST_CASE("BattleFlow music bank reload matches the pinned handler") {
    for (u8 emi : {u8{0}, u8{1}}) {
        for (u8 options : {u8{0}, kOptionKeepBgm}) {
            for (u8 bgm : {u8{0xFF}, u8{0}, u8{1}, u8{64}}) {
                for (u8 result : {u8{0}, u8{0x10}, u8{kResultVictory | 0x10}}) {
                    State s = base_state();
                    s.emi_ready = emi;
                    s.options = options;
                    s.snd_bgm_id = bgm;
                    s.result = result;
                    s.emi_stream_flags = 0x80u;
                    s.phase_substep = 1u;
                    run_check(s, reference_reload_music_bank,
                              [](const Policy& p, MockBoundary& b) { p.reload_music_bank(b); });
                }
            }
        }
    }

    Policy policy;
    policy.bgm_stream_flags = [](u8) noexcept -> u8 { return 0x40u; };
    State custom = base_state();
    custom.options = 0u;
    custom.snd_bgm_id = 7u;
    custom.result = 0x10u;
    custom.emi_stream_flags = 0x04u;
    MockBoundary boundary{custom, nullptr};
    policy.reload_music_bank(boundary);
    CHECK(custom.emi_stream_flags == 0x44u);
    CHECK(custom.pending_sep == 7u);
    CHECK(custom.pending_seq == 8u);
    CHECK(custom.step_counter == 0x207u);
}

TEST_CASE("BattleFlow party writeback and result window match the pinned handlers") {
    for (u8 count : {u8{0}, u8{1}, u8{2}, u8{3}}) {
        for (u8 fatigue0 : {u8{0}, u8{4}, u8{5}, u8{9}}) {
            State s = base_state();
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
            run_check(s, reference_write_back_party, [](const Policy& p, MockBoundary& b) { p.write_back_party(b); });
        }
    }

    for (u8 idle : {u8{0}, u8{1}}) {
        for (u8 substep : {u8{0}, u8{1}, u8{2}}) {
            State s = base_state();
            s.window_idle = idle;
            s.phase_substep = substep;
            s.area_draw_flags = 0x80u;
            run_check(s, reference_result_wait_window,
                      [](const Policy& p, MockBoundary& b) { p.result_wait_window(b); });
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
    REQUIRE(policy.valid());

    State spawn = base_state();
    spawn.party_count = 1u;
    spawn.selection = 0u;
    spawn.members[0].action_flags = kActionForm;
    spawn.members[0].character_id = 4u;
    {
        MockBoundary boundary{spawn, nullptr};
        policy.form_end_spawn(boundary);
    }
    REQUIRE(spawn.log.size() == 1u);
    CHECK(spawn.log[0].kind == Act::AllocEffect);
    CHECK(spawn.log[0].a == 0u);
    CHECK(spawn.log[0].b == 44u);
    CHECK(spawn.selection == 1u);
    CHECK(spawn.phase_substep == 2u);

    State overlay = base_state();
    overlay.selection = 3u;
    overlay.result = kResultDefeat;
    overlay.encounter = 0u;
    overlay.phase_step = 3u;
    {
        MockBoundary boundary{overlay, nullptr};
        policy.load_end_overlay(boundary);
    }
    CHECK(overlay.phase_step == 7u);
    bool loaded_overlay = false;
    for (const auto& event : overlay.log) {
        if (event.kind == Act::LoadArchive && event.a == 2u) loaded_overlay = true;
    }
    CHECK(loaded_overlay);

    State writeback = base_state();
    writeback.party_count = 1u;
    writeback.members[0].status = kStatusKo;
    writeback.members[0].character_id = 7u;
    writeback.members[0].character_index = 3u;
    writeback.chars[3].fatigue = 2u;
    writeback.chars[3].party_flags = 0xFFu;
    {
        MockBoundary boundary{writeback, nullptr};
        policy.write_back_party(boundary);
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
