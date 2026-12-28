#include <bof3/assets/schema/content.hpp>
#include <bof3/render/ui/view_model_snapshot.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/party/party.hpp>

#include <algorithm>

namespace bof3::ui {
namespace {

constexpr i64 kPercentScale = 100;
constexpr usize kFieldBindCount = 3u;
constexpr usize kPartyLeadBindCount = 3u;
constexpr usize kDialogueBindCount = 5u;

[[nodiscard]] i64 SafePercent(i64 value, i64 maximum) noexcept {
    if (maximum <= 0) return 0;
    return std::clamp<i64>((value * kPercentScale) / maximum, 0, kPercentScale);
}

} // namespace

Opt<UIBackendKind> ParseUIBackendKind(StrView flag_value) noexcept {
    if (flag_value == "retail" || flag_value == "classic") {
        return UIBackendKind::Retail;
    }
    if (flag_value == "document" || flag_value == "modern" || flag_value == "overlay") {
        return UIBackendKind::Document;
    }
    return std::nullopt;
}

StrView UIBackendKindName(UIBackendKind kind) noexcept {
    return kind == UIBackendKind::Document ? "document" : "retail";
}

void ZeroAllocUIViewModel::SetBackend(UIBackendKind kind) noexcept {
    if (m_backend == kind) return;
    m_backend = kind;
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Backend);
}

void ZeroAllocUIViewModel::SetField(StrView area_name, StrView play_clock, i64 zenny) noexcept {
    m_area_name.Assign(area_name);
    m_play_clock.Assign(play_clock);
    m_zenny = zenny;
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Field);
}

void ZeroAllocUIViewModel::SetPartyMember(usize index, StrView name, u8 portrait_actor, u32 level, i64 hp, i64 max_hp,
                                          i64 ap, i64 max_ap, bool active) noexcept {
    if (index >= kMaxPartyHudMembers) return;
    auto& m = m_party[index];
    m.name.Assign(name);
    m.portrait_actor = portrait_actor;
    m.level = level;
    m.hp = hp;
    m.max_hp = std::max<i64>(1, max_hp);
    m.ap = ap;
    m.max_ap = std::max<i64>(1, max_ap);
    m.active = active;
    m_party_count = std::max(m_party_count, index + 1u);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Party);
}

void ZeroAllocUIViewModel::SetPartyCount(usize count) noexcept {
    m_party_count = std::min(count, kMaxPartyHudMembers);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Party);
}

void ZeroAllocUIViewModel::SetEnemy(usize index, StrView name, i64 hp, i64 max_hp, bool alive) noexcept {
    if (index >= kMaxBattleHudEnemies) return;
    auto& e = m_enemies[index];
    e.name.Assign(name);
    e.hp = hp;
    e.max_hp = std::max<i64>(1, max_hp);
    e.alive = alive;
    m_enemy_count = std::max(m_enemy_count, index + 1u);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Battle);
}

void ZeroAllocUIViewModel::SetEnemyCount(usize count) noexcept {
    m_enemy_count = std::min(count, kMaxBattleHudEnemies);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Battle);
}

void ZeroAllocUIViewModel::SetDialogue(StrView speaker, StrView body, u8 portrait_actor, FacialMood mood, Viseme viseme,
                                       bool active, bool waiting_for_page) noexcept {
    m_dialogue.speaker.Assign(speaker);
    m_dialogue.body.Assign(body);
    m_dialogue.portrait_actor = portrait_actor;
    m_dialogue.mood = mood;
    m_dialogue.viseme = viseme;
    m_dialogue.active = active;
    m_dialogue.waiting_for_page = waiting_for_page;
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Dialogue);
}

void ZeroAllocUIViewModel::SetDialogueChoices(Span<const StrView> choices, u8 selected) noexcept {
    const usize count = std::min(choices.size(), kMaxDialogueChoices);
    for (usize i = 0u; i < count; ++i) {
        m_dialogue.choices[i].Assign(choices[i]);
    }
    m_dialogue.choice_count = static_cast<u8>(count);
    m_dialogue.selected_choice = count > 0u ? static_cast<u8>(std::min<usize>(selected, count - 1u)) : 0u;
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::Dialogue);
}

void ZeroAllocUIViewModel::SetSaveSlot(usize index, const ZeroAllocSaveSlot& slot) noexcept {
    if (index >= kMaxSaveBrowserSlots) return;
    m_save_slots[index] = slot;
    m_save_slot_count = std::max(m_save_slot_count, index + 1u);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::SaveSlots);
}

void ZeroAllocUIViewModel::SetSaveSlotCount(usize count) noexcept {
    m_save_slot_count = std::min(count, kMaxSaveBrowserSlots);
    m_dirty_mask |= SnapshotDirtyBit(SnapshotDirty::SaveSlots);
}

void ZeroAllocUIViewModel::SyncFromPartyRoster(const party::PartyRoster& roster) noexcept {
    usize slot = 0u;
    for (const CharacterId id : roster.active_members) {
        if (slot >= kMaxPartyHudMembers) break;
        const auto* ch = roster.Find(id);
        if (ch == nullptr) continue;
        const StrView name = ch->identity.name[0] != '\0' ? StrView{ch->identity.name.data()} : StrView{"Ryu"};
        const u32 level = static_cast<u32>(std::max<i64>(1, ch->stats.level > 0 ? ch->stats.level : ch->base.level));
        SetPartyMember(slot++, name, static_cast<u8>(ch->identity.character_id % kPortraitActorCount), level,
                       ch->vitals.hp, ch->stats.max_hp, ch->vitals.ap, ch->stats.max_ap, true);
    }
    SetPartyCount(slot);
}

void ZeroAllocUIViewModel::SyncFromBattleRoster(const battle::BattleRoster& roster, Span<const BattlerId> enemies,
                                                Span<const bof3::Enemy> enemy_defs) noexcept {
    usize slot = 0u;
    for (usize i = 0u; i < enemies.size() && slot < kMaxBattleHudEnemies; ++i) {
        const auto* actor = roster.Find(enemies[i]);
        if (actor == nullptr) continue;
        StrView name = "Enemy";
        if (i < enemy_defs.size() && !enemy_defs[i].name.empty()) {
            name = enemy_defs[i].name;
        } else if (actor->identity.name[0] != '\0') {
            name = StrView{actor->identity.name.data()};
        }
        SetEnemy(slot++, name, actor->vitals.hp, actor->stats.max_hp, actor->vitals.Alive());
    }
    SetEnemyCount(slot);
}

usize ZeroAllocUIViewModel::SyncToSink(UIModelSink& sink) noexcept {
    if (m_dirty_mask == 0u) return 0u;
    usize synced = 0u;
    const auto take = [this](SnapshotDirty flag) noexcept {
        const u16 bit = SnapshotDirtyBit(flag);
        if ((m_dirty_mask & bit) == 0u) return false;
        m_dirty_mask = static_cast<u16>(m_dirty_mask & ~bit);
        return true;
    };

    if (take(SnapshotDirty::Backend)) {
        sink.BindBool("ui.backend_document", m_backend == UIBackendKind::Document);
        sink.BindText("ui.backend", UIBackendKindName(m_backend));
        synced += 2u;
    }
    if (take(SnapshotDirty::Field)) {
        sink.BindInt("field.currency", m_zenny);
        sink.BindText("field.area_name", m_area_name.View());
        sink.BindText("field.play_clock", m_play_clock.View());
        synced += kFieldBindCount;
    }
    if (take(SnapshotDirty::Party)) {
        sink.BindInt("party.count", static_cast<i64>(m_party_count));
        ++synced;
        if (m_party_count > 0u) {
            sink.BindText("party.lead.name", m_party[0].name.View());
            sink.BindInt("party.lead.hp_percent", SafePercent(m_party[0].hp, m_party[0].max_hp));
            sink.BindInt("party.lead.ap_percent", SafePercent(m_party[0].ap, m_party[0].max_ap));
            synced += kPartyLeadBindCount;
        }
    }
    if (take(SnapshotDirty::Battle)) {
        sink.BindInt("battle.enemies.count", static_cast<i64>(m_enemy_count));
        ++synced;
    }
    if (take(SnapshotDirty::Dialogue)) {
        sink.BindBool("dialogue.active", m_dialogue.active);
        sink.BindText("dialogue.speaker", m_dialogue.speaker.View());
        sink.BindText("dialogue.body", m_dialogue.body.View());
        sink.BindInt("dialogue.choices.count", static_cast<i64>(m_dialogue.choice_count));
        sink.BindBool("dialogue.waiting_for_page", m_dialogue.waiting_for_page);
        synced += kDialogueBindCount;
    }
    if (take(SnapshotDirty::SaveSlots)) {
        sink.BindInt("save_slots.count", static_cast<i64>(m_save_slot_count));
        ++synced;
    }
    return synced;
}

} // namespace bof3::ui
