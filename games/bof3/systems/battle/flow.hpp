#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Battle/03 result and field-return flow. Decisions and per-world tuning live
// here; the adapter supplies concrete callbacks for provider state and effects.
struct BattleFlow {
    static constexpr u16 kStatusConfused = 1u << 5;
    static constexpr u16 kStatusPoisoned = 1u << 7;
    static constexpr u16 kStatusEgg = 1u << 11;
    static constexpr u16 kStatusKo = 1u << 14;
    static constexpr u16 kStatusCureMask = static_cast<u16>(~(kStatusKo | kStatusPoisoned | kStatusConfused));

    static constexpr u8 kOptionKeepBgm = 1u << 6;
    static constexpr u8 kResultDefeat = 1u << 0;
    static constexpr u8 kResultVictory = 1u << 1;
    static constexpr u8 kResultNoBgm = 1u << 3;
    static constexpr u8 kResultMusicFlag = 1u << 4;

    static constexpr u8 kModeEntrance = 0;
    static constexpr u64 kPartySlots = 3;
    static constexpr u64 kCharacterRei = 4;
    static constexpr u8 kNoBgmTrack = 0xFF;
    static constexpr u8 kResultStepEnd = 1;
    static constexpr u8 kResultStepOverlay = 2;
    static constexpr u8 kFormEffectRei = 11u;
    static constexpr u8 kFormEffectDefault = 12u;
    static constexpr u8 kBgmStreamFlagMusic = 0x60u;
    static constexpr u8 kBgmStreamFlagDefault = 0x20u;
    static constexpr u32 kSequenceVolume = 0x64u;
    static constexpr u32 kAreaReloadStep = 4u;
    static constexpr u32 kDefaultKoFatigueLimit = 5u;

    enum class Archive : u8 { None, BattleEnd, BattleOverlay };

    struct FormEffect {
        u8 effect_id{};
        bool clear_queued{};

        friend constexpr bool operator==(const FormEffect&, const FormEffect&) noexcept = default;
    };

    FormEffect (*form_effect)(u64 character_id) noexcept = [](u64 character_id) noexcept -> FormEffect {
        if (character_id == kCharacterRei) return {kFormEffectRei, false};
        return {kFormEffectDefault, true};
    };

    u8 (*result_step)(u8 result, u8 current_step) noexcept = [](u8 result, u8 current_step) noexcept -> u8 {
        u8 step = current_step;
        if ((result & kResultDefeat) != 0u) step = kResultStepOverlay;
        if ((result & kResultVictory) != 0u) step = kResultStepEnd;
        return step;
    };

    Archive (*result_archive)(u8 step) noexcept = [](u8 step) noexcept -> Archive {
        if (step == kResultStepEnd) return Archive::BattleEnd;
        if (step == kResultStepOverlay) return Archive::BattleOverlay;
        return Archive::None;
    };

    u8 (*bgm_stream_flags)(u8 result) noexcept = [](u8 result) noexcept -> u8 {
        return (result & kResultMusicFlag) != 0u ? kBgmStreamFlagMusic : kBgmStreamFlagDefault;
    };

    u32 ko_hp{1};
    u32 ko_willpower{1};
    u32 ko_fatigue_limit{kDefaultKoFatigueLimit};

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return form_effect && result_step && result_archive && bgm_stream_flags;
    }

    template <class Boundary> void FormEndBegin(Boundary& b) const noexcept {
        const u8 next = static_cast<u8>(b.Substep() + 1u);
        b.SetPanelMode(0u);
        b.SetSelection(0u);
        b.SetSubstep(next);
    }

    template <class Boundary> void FormEndSpawn(Boundary& b) const noexcept {
        u64 cursor = b.Selection();
        const u64 count = b.PartyCount();
        if (cursor < count) {
            do {
                if (!b.SlotBlocked(cursor) && b.DragonFormAction(cursor)) {
                    b.MarkFormEffectPlaying(cursor);
                    const FormEffect effect = form_effect(b.CharacterId(cursor));
                    if (effect.clear_queued) b.ClearQueuedForms();
                    b.AllocBattlerEffect(cursor, effect.effect_id);
                    b.SetSelection(cursor + 1u);
                    b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
                    return;
                }
                ++cursor;
            } while (cursor < count);
            b.SetSelection(cursor);
        }
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void LoadEndOverlay(Boundary& b) const noexcept {
        const u64 count = b.PartyCount();
        for (u64 i = 0u; i < count; ++i) {
            if (b.FormEffectPlaying(i)) return;
        }
        if (b.Selection() != count) {
            b.SetSubstep(static_cast<u8>(b.Substep() - 1u));
            return;
        }

        if ((b.Result() & kResultDefeat) == 0u) {
            u64 i = 0u;
            if (i < b.Selection()) {
                do {
                    b.SelectPartyWork(i);
                    if ((b.MemberStatus(i) & kStatusEgg) != 0u) {
                        b.EggRestore(i);
                        b.CureStatus(i, static_cast<u16>(b.MemberStatus(i) & ~kStatusKo));
                    }
                    b.CureStatus(i, static_cast<u16>(b.MemberStatus(i) & kStatusCureMask));
                    b.PaletteFree(i);
                    b.RestoreQueuedItem(i);
                    ++i;
                } while (i < b.PartyCount());
            }
            b.ClearActionLock();
        }

        if (b.EncounterRandom()) b.SetStep(result_step(b.Result(), b.Step()));
        b.ChooseEnding();
        b.SetBankLayout(0u);
        const Archive archive = result_archive(b.Step());
        if (archive != Archive::None) b.LoadResultArchive(archive);
        b.SetSubstep(0u);
    }

    template <class Boundary> void ResultVictoryStart(Boundary& b) const noexcept {
        for (u64 i = 0u; i < kPartySlots; ++i) {
            if (b.MemberInUse(i)) b.SetMemberMode(i, 2u);
        }
        if ((b.Options() & kOptionKeepBgm) == 0u) {
            b.StopAllSequences();
            b.PlaySequence(0u, 1u, kSequenceVolume, kSequenceVolume);
        }
        b.OpenPanel();
        b.PlayVictorySe();
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ResultVictoryWait(Boundary& b) const noexcept {
        if (b.EmiReady() && b.PadPressed()) b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ResultDefeatStart(Boundary& b) const noexcept {
        if ((b.Options() & kOptionKeepBgm) == 0u) {
            b.StopAllSequences();
            b.PlaySequence(0u, 2u, kSequenceVolume, kSequenceVolume);
        }
        b.OpenPanel();
        b.SetDefeatMessage();
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ResultDefeatWait(Boundary& b) const noexcept {
        if (b.EmiReady()) b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ReloadPartySprites(Boundary& b) const noexcept {
        const u64 count = b.PartyCount();
        for (u64 i = 0u; i < count; ++i) {
            if (b.FormEffectPlaying(i)) return;
        }
        if (b.Selection() != count) {
            b.SetSubstep(static_cast<u8>(b.Substep() - 1u));
            return;
        }
        b.SetBankLayout(0u);
        for (u64 i = 0u; i < count; ++i) {
            b.CureStatus(i, static_cast<u16>(b.MemberStatus(i) & kStatusCureMask));
            b.PaletteFree(i);
        }
        for (u64 i = 0u; i < count; ++i) {
            if (b.MemberInUse(i)) b.RestagePartyScript(i);
        }
        b.LoadPartyFamily();
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ReloadAreaAudio(Boundary& b) const noexcept {
        if (!b.EmiReady()) return;
        b.ReloadAreaArchive();
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void WaitAreaReload(Boundary& b) const noexcept {
        if (!b.EmiReady()) return;
        b.SetStep(kAreaReloadStep);
        b.SetSubstep(0u);
    }

    template <class Boundary> void ReloadFieldText(Boundary& b) const noexcept {
        b.SaveMemberStats(0u);
        b.SaveMemberStats(1u);
        b.SaveMemberStats(2u);
        b.ResetPanelTasks();
        b.LoadFieldTextArchive();
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void ReloadMusicBank(Boundary& b) const noexcept {
        if (!b.EmiReady()) return;
        b.EndHook();
        if ((b.Options() & kOptionKeepBgm) == 0u) {
            b.StopAllSequences();
            const u8 action = b.SndBgmId();
            if (action != kNoBgmTrack) {
                const u8 flags = bgm_stream_flags(b.Result());
                b.RestoreBgm(action, flags);
            } else {
                b.SetResult(static_cast<u8>(b.Result() | kResultNoBgm));
            }
        }
        b.SetSubstep(static_cast<u8>(b.Substep() + 1u));
    }

    template <class Boundary> void WriteBackParty(Boundary& b) const noexcept {
        b.ClearEnemyBattlers();
        b.ClearEffectSlots();
        const u64 count = b.PartyCount();
        for (u64 i = 0u; i < count; ++i) {
            if ((b.MemberStatus(i) & kStatusKo) != 0u) {
                const u32 fatigue = b.SavedFatigue(i);
                const u32 next = fatigue < ko_fatigue_limit ? fatigue + 1u : fatigue;
                b.RecoverKoMember(i, ko_hp, ko_willpower, next);
            }
        }
        b.CopyCharactersToMembers();
        b.SetEventFlags(0u);
        b.SetPhaseUi(kModeEntrance, 0u);
        b.SetUiMode(0u);
        b.IncrementEntrySubstep();
    }

    template <class Boundary> void ResultWaitWindow(Boundary& b) const noexcept {
        if (!b.WindowEffectIdle()) return;
        const u8 next = static_cast<u8>(b.Substep() - 1u);
        b.SetAreaDrawFlags(0u);
        b.SetSubstep(next);
    }
};

} // namespace bof3
