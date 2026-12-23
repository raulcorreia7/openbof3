#include "menu/field_menu.hpp"

#include <bof3/systems/post_battle_recovery.hpp>

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace bof3 {
using namespace core::literals;
namespace {

constexpr usize kTabCount = std::to_underlying(MenuTab::Count);
constexpr f32 kOuterX = 8.0f;
constexpr f32 kOuterY = 8.0f;
constexpr f32 kOuterW = 304.0f;
constexpr f32 kOuterH = 224.0f;
constexpr f32 kTabH = 16.0f;
constexpr f32 kContentY = 30.0f;
constexpr f32 kContentH = 178.0f;
constexpr f32 kFooterY = 212.0f;
constexpr f32 kRowStepPx = 14.0f;
constexpr f32 kFontPx = 9.0f;
constexpr usize kMaxVisibleRows = 10u;

constexpr std::array<StrView, kTabCount> kTabLabels = {{
    "Item",
    "Magic",
    "Equip",
    "Status",
    "Form",
    "Switch",
    "Skill",
    "Config",
}};

constexpr std::array<cstr, ElementalAffinity::kElementCount> kElementNames = {{
    "Fir", "Wat", "Wnd", "Ear", "Hol", "Dth", "Psn", "Slp", "Stn",
}};

[[nodiscard]] const Item* FindItemForStack(const GameContent* content, core::StrID id) noexcept {
    if (content == nullptr) return nullptr;
    for (const auto& item : content->items) {
        if (core::StrID{std::format("item.{}", item.id)} == id || core::StrID{item.name} == id) {
            return &item;
        }
    }
    return nullptr;
}

[[nodiscard]] Str ResolveMasterName(const MenuBindings& bindings, core::StrID master_id) {
    if (master_id.empty()) return "None";
    for (const auto& m : bindings.masters) {
        if (m.master_id == master_id) return m.name;
    }
    return std::format("Master {:X}", master_id.hash);
}

[[nodiscard]] core::StrID SlotIdFromCategory(u32 slot_code) noexcept {
    switch (slot_code) {
    case 1u:
        return "slot.weapon"_id;
    case 2u:
        return "slot.armor"_id;
    case 3u:
        return "slot.accessory1"_id;
    default:
        return "slot.gear"_id;
    }
}

[[nodiscard]] usize MoveCursor(usize cur, usize count, u32 repeated) noexcept {
    if (count == 0u) return 0u;
    usize next = std::min(cur, count - 1u);
    if ((repeated & ENGINE_INPUT_UP) != 0u) next = (next + count - 1u) % count;
    if ((repeated & ENGINE_INPUT_DOWN) != 0u) next = (next + 1u) % count;
    return next;
}

[[nodiscard]] Str MemberName(const entt::registry& reg, entt::entity e) {
    if (const auto* id = reg.try_get<CharacterIdentity>(e)) {
        const usize len = std::min<usize>(CharacterIdentity::kNameCapacity, strnlen(id->name.data(), id->name.size()));
        if (len > 0u) return Str(id->name.data(), len);
    }
    return "Ally";
}

[[nodiscard]] const Ability* FindAbility(const GameContent* content, u32 id) noexcept {
    if (content == nullptr) return nullptr;
    for (const auto& ab : content->abilities) {
        if (ab.id == id) return &ab;
    }
    return nullptr;
}

[[nodiscard]] bool UseConsumable(entt::registry& reg, entt::entity target, const Item& item) {
    if (target == entt::null || !reg.valid(target)) return false;
    auto* vit = reg.try_get<systems::Vitals>(target);
    const auto* res = reg.try_get<systems::ResolvedAttributes>(target);
    const i64 max_hp = res != nullptr ? res->max_hp : (vit != nullptr ? vit->hp : 1);
    const i64 max_ap = res != nullptr ? res->max_ap : (vit != nullptr ? vit->ap : 0);
    if (vit == nullptr) return false;
    if (item.category == 0u) {
        const i64 gain = item.magnitude > 0u ? static_cast<i64>(item.magnitude) : 50;
        vit->hp = std::min(max_hp, vit->hp + gain);
        if (item.effect == 2u) {
            vit->ap = std::min(max_ap, vit->ap + gain);
        } else if (item.effect == 3u) {
            if (auto* cond = reg.try_get<systems::PartyCondition>(target)) {
                cond->status_mask &= ~systems::kAllNegativeStatusMask;
            }
            if (auto* ail = reg.try_get<StatusAilments>(target)) {
                ail->mask = 0u;
                ail->turns.fill(0u);
            }
        }
        return true;
    }
    return false;
}

} // namespace

const FormationSpec& GetFormationSpec(usize index) noexcept {
    return FormationPresetTable::kPresets[index % kFormationCount];
}

void FieldMenu::Open(MenuTab initial_tab) noexcept {
    m_open = true;
    m_tab = initial_tab;
    m_row = 0u;
    m_sub_row = 0u;
    m_status.clear();
    m_config_window.Reset();
}

void FieldMenu::SelectTab(MenuTab tab) noexcept {
    m_tab = tab;
    m_row = 0u;
    m_sub_row = 0u;
    if (tab == MenuTab::Config) m_config_window.Reset();
}

void FieldMenu::SetFormation(usize index) noexcept {
    m_formation_index = index % kFormationCount;
}

entt::entity FieldMenu::ActiveMember(const MenuBindings& bindings) const noexcept {
    if (bindings.roster == nullptr || bindings.roster->active_members.empty()) return entt::null;
    const usize idx = std::min(m_member_index, bindings.roster->active_members.size() - 1u);
    return bindings.roster->active_members[idx];
}

void FieldMenu::AutoSortInventory(systems::Inventory& inventory, const GameContent* content) {
    std::ranges::stable_sort(inventory.stacks, [content](const systems::ItemStack& a, const systems::ItemStack& b) {
        const Item* ia = FindItemForStack(content, a.item_id);
        const Item* ib = FindItemForStack(content, b.item_id);
        const u32 cat_a = ia != nullptr ? ia->category : 0xFFFFu;
        const u32 cat_b = ib != nullptr ? ib->category : 0xFFFFu;
        if (cat_a != cat_b) return cat_a < cat_b;
        const u32 id_a = ia != nullptr ? ia->id : 0xFFFFu;
        const u32 id_b = ib != nullptr ? ib->id : 0xFFFFu;
        if (id_a != id_b) return id_a < id_b;
        return a.item_id.hash < b.item_id.hash;
    });
}

bool FieldMenu::IsItemEligible(const Item& item, u32 char_bit) noexcept {
    if (item.eligible == 0u) return true;
    return (item.eligible & (1u << char_bit)) != 0u;
}

EquipStatDelta FieldMenu::PreviewEquipDelta(const entt::registry& reg, entt::entity member, const Item& candidate,
                                            u32 equip_slot, const GameContent* content) noexcept {
    EquipStatDelta delta{};
    u32 char_bit = 0u;
    if (const auto* prog = reg.try_get<MemberProgression>(member)) {
        char_bit = prog->class_bit;
    } else if (const auto* id = reg.try_get<CharacterIdentity>(member)) {
        char_bit = id->character_id;
    }
    delta.eligible = IsItemEligible(candidate, char_bit);
    i64 old_pwr = 0;
    i64 old_def = 0;
    i64 old_agl = 0;
    i64 old_int = 0;
    const core::StrID slot_id = SlotIdFromCategory(equip_slot != 0u ? equip_slot : candidate.slot);
    if (const auto* gear = reg.try_get<systems::EquippedGear>(member)) {
        const entt::entity old_ent = gear->find(slot_id);
        if (old_ent != entt::null && reg.valid(old_ent)) {
            if (const auto* uniq = reg.try_get<systems::UniqueItem>(old_ent)) {
                for (const auto& mod : uniq->rolled_modifiers) {
                    if (mod.stat == systems::StatKind::Power) old_pwr += static_cast<i64>(mod.value);
                    if (mod.stat == systems::StatKind::Defense) old_def += static_cast<i64>(mod.value);
                    if (mod.stat == systems::StatKind::Agility) old_agl += static_cast<i64>(mod.value);
                    if (mod.stat == systems::StatKind::Intelligence) old_int += static_cast<i64>(mod.value);
                }
            }
        }
    }
    (void)content;
    delta.power = static_cast<i64>(candidate.pwr) - old_pwr;
    delta.defense = static_cast<i64>(candidate.def) - old_def;
    delta.agility = static_cast<i64>(candidate.agl) - old_agl;
    delta.intelligence = static_cast<i64>(candidate.intl) - old_int;
    return delta;
}

bool FieldMenu::EquipCatalogItem(entt::registry& reg, entt::entity member, systems::Inventory& inventory,
                                 const Item& item, core::StrID slot_id, u32 char_bit) {
    if (!IsItemEligible(item, char_bit)) return false;
    const core::StrID stack_id{std::format("item.{}", item.id)};
    if (!systems::RemoveStack(inventory, stack_id, 1)) return false;
    systems::UniqueItem spec{};
    spec.prototype_id = stack_id;
    spec.display_name = item.name;
    spec.rolled_modifiers.push_back({slot_id, member, systems::StatKind::Power, systems::ModifierOp::Flat,
                                     static_cast<f64>(item.pwr), 0, systems::kPermanentTurns});
    spec.rolled_modifiers.push_back({slot_id, member, systems::StatKind::Defense, systems::ModifierOp::Flat,
                                     static_cast<f64>(item.def), 0, systems::kPermanentTurns});
    spec.rolled_modifiers.push_back({slot_id, member, systems::StatKind::Agility, systems::ModifierOp::Flat,
                                     static_cast<f64>(item.agl), 0, systems::kPermanentTurns});
    spec.rolled_modifiers.push_back({slot_id, member, systems::StatKind::Intelligence, systems::ModifierOp::Flat,
                                     static_cast<f64>(item.intl), 0, systems::kPermanentTurns});
    const entt::entity gear_ent = systems::CreateUniqueItem(reg, inventory, spec);
    const bool equipped = systems::EquipUniqueItem(reg, member, inventory, slot_id, gear_ent);
    (void)systems::ResolveDirtyStats(reg);
    return equipped;
}

i64 FieldMenu::SkillInkCount(const systems::Inventory& inventory, const GameContent* content) noexcept {
    i64 total = systems::StackCount(inventory, kSkillInkItemId);
    if (content != nullptr) {
        const core::StrID numeric_id{std::format("item.{}", kSkillInkItemIndex)};
        total += systems::StackCount(inventory, numeric_id);
    }
    return total;
}

bool FieldMenu::TransferSkillNote(entt::registry& reg, systems::Inventory& inventory, entt::entity donor,
                                  entt::entity recipient, u32 skill_id, bool free_skill_notes) {
    if (donor == entt::null || recipient == entt::null || !reg.valid(donor) || !reg.valid(recipient)) return false;
    auto* donor_prog = reg.try_get<MemberProgression>(donor);
    if (donor_prog == nullptr) return false;
    if (!std::ranges::contains(donor_prog->learned_enemy_skills, skill_id)) return false;
    auto& recip_prog = reg.get_or_emplace<MemberProgression>(recipient);
    if (std::ranges::contains(recip_prog.learned_enemy_skills, skill_id)) return false;
    if (!free_skill_notes) {
        if (!systems::RemoveStack(inventory, kSkillInkItemId, 1)) {
            const core::StrID num_id{std::format("item.{}", kSkillInkItemIndex)};
            if (!systems::RemoveStack(inventory, num_id, 1)) return false;
        }
    }
    recip_prog.learned_enemy_skills.push_back(skill_id);
    return true;
}

void FieldMenu::TickItems(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.inventory == nullptr || bindings.registry == nullptr) return;
    if ((pressed & ENGINE_INPUT_AUX_NORTH) != 0u) {
        AutoSortInventory(*bindings.inventory, bindings.content);
        m_status = "Inventory sorted";
        m_row = 0u;
        return;
    }
    const usize count = bindings.inventory->stacks.size();
    m_row = MoveCursor(m_row, count, repeated);
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && m_row < count) {
        const auto stack = bindings.inventory->stacks[m_row];
        const Item* item = FindItemForStack(bindings.content, stack.item_id);
        const entt::entity member = ActiveMember(bindings);
        if (item != nullptr && UseConsumable(*bindings.registry, member, *item)) {
            (void)systems::RemoveStack(*bindings.inventory, stack.item_id, 1);
            m_status = std::format("Used {}", item->name);
        } else {
            m_status = "Cannot use here";
        }
    }
}

void FieldMenu::TickMagic(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.registry == nullptr) return;
    const entt::entity member = ActiveMember(bindings);
    const auto* prog = member != entt::null ? bindings.registry->try_get<MemberProgression>(member) : nullptr;
    const usize count = prog != nullptr ? prog->learned_abilities.size() : 0u;
    m_row = MoveCursor(m_row, count, repeated);
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && prog != nullptr && m_row < count) {
        const Ability* ab = FindAbility(bindings.content, prog->learned_abilities[m_row]);
        auto* vit = bindings.registry->try_get<systems::Vitals>(member);
        const auto* res = bindings.registry->try_get<systems::ResolvedAttributes>(member);
        if (ab != nullptr && vit != nullptr && vit->ap >= static_cast<i64>(ab->cost)) {
            vit->ap -= static_cast<i64>(ab->cost);
            const i64 max_hp = res != nullptr ? res->max_hp : vit->hp;
            const i64 heal = ab->power > 0u ? static_cast<i64>(ab->power) : 40;
            vit->hp = std::min(max_hp, vit->hp + heal);
            m_status = std::format("Cast {}", ab->name);
        } else {
            m_status = "Not enough AP";
        }
    }
}

void FieldMenu::TickEquip(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.registry == nullptr || bindings.inventory == nullptr || bindings.content == nullptr) return;
    const entt::entity member = ActiveMember(bindings);
    if (member == entt::null) return;
    std::vector<const Item*> equippable;
    for (const auto& stack : bindings.inventory->stacks) {
        if (const Item* it = FindItemForStack(bindings.content, stack.item_id); it != nullptr && it->slot != 0u) {
            equippable.push_back(it);
        }
    }
    m_row = MoveCursor(m_row, equippable.size(), repeated);
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && m_row < equippable.size()) {
        const Item* item = equippable[m_row];
        const auto* prog = bindings.registry->try_get<MemberProgression>(member);
        const u32 char_bit = prog != nullptr ? prog->class_bit : 0u;
        const core::StrID slot_id = SlotIdFromCategory(item->slot);
        if (EquipCatalogItem(*bindings.registry, member, *bindings.inventory, *item, slot_id, char_bit)) {
            m_status = std::format("Equipped {}", item->name);
        } else {
            m_status = "Cannot equip";
        }
    }
}

void FieldMenu::TickStatus(u32 repeated, u32, MenuBindings& bindings) {
    if (bindings.roster == nullptr) return;
    m_member_index = MoveCursor(m_member_index, bindings.roster->active_members.size(), repeated);
}

void FieldMenu::TickFormation(u32 repeated, u32 pressed, MenuBindings& bindings) {
    const usize prev = m_formation_index;
    m_formation_index = MoveCursor(m_formation_index, kFormationCount, repeated);
    if (m_formation_index != prev) {
        m_status = std::format("Formation: {}", GetFormationSpec(m_formation_index).name);
    }
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && bindings.roster != nullptr &&
        bindings.roster->active_members.size() >= 2u) {
        const usize a = m_sub_row % bindings.roster->active_members.size();
        const usize b = (a + 1u) % bindings.roster->active_members.size();
        std::swap(bindings.roster->active_members[a], bindings.roster->active_members[b]);
        m_sub_row = b;
        m_status = "Order swapped";
    }
}

void FieldMenu::TickSwitch(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.registry == nullptr || bindings.roster == nullptr || bindings.config == nullptr) return;
    const auto mode = bindings.config->party_change;
    if (mode == systems::PartyChangeMode::Off) {
        m_status = "Party change off";
        return;
    }
    const usize reserve_count = bindings.roster->reserve_members.size();
    m_row = MoveCursor(m_row, reserve_count, repeated);
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && m_row < reserve_count && !bindings.roster->active_members.empty()) {
        const entt::entity active = bindings.roster->active_members[m_member_index % bindings.roster->active_members.size()];
        const entt::entity reserve = bindings.roster->reserve_members[m_row];
        if (systems::SwapPartyMemberAnywhere(*bindings.registry, *bindings.roster, active, reserve, mode)) {
            m_status = "Party swapped";
        } else {
            m_status = "Member unavailable";
        }
    }
}

void FieldMenu::TickSkillNotes(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.registry == nullptr || bindings.inventory == nullptr || bindings.roster == nullptr) return;
    const entt::entity donor = ActiveMember(bindings);
    const auto* prog = donor != entt::null ? bindings.registry->try_get<MemberProgression>(donor) : nullptr;
    const usize count = prog != nullptr ? prog->learned_enemy_skills.size() : 0u;
    m_row = MoveCursor(m_row, count, repeated);
    if ((pressed & ENGINE_INPUT_CONFIRM) != 0u && prog != nullptr && m_row < count &&
        bindings.roster->active_members.size() >= 2u) {
        const usize target_idx = (m_member_index + 1u) % bindings.roster->active_members.size();
        const entt::entity target = bindings.roster->active_members[target_idx];
        if (TransferSkillNote(*bindings.registry, *bindings.inventory, donor, target, prog->learned_enemy_skills[m_row],
                              bindings.free_skill_notes)) {
            m_status = "Skill copied";
        } else {
            m_status = "Need Skill Ink";
        }
    }
}

void FieldMenu::TickConfig(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (bindings.config == nullptr) return;
    GameOptions opts{bindings.config->message_speed, bindings.config->window_style, bindings.config->window_clut,
                     bindings.config->mono_sound,    bindings.config->autorun,      bindings.config->controller_preset};
    const auto res = m_config_window.Tick(repeated, pressed, opts);
    bindings.config->message_speed = opts.message_speed;
    bindings.config->window_style = opts.window_style;
    bindings.config->window_clut = opts.window_clut;
    bindings.config->mono_sound = opts.mono_sound;
    bindings.config->autorun = opts.autorun;
    bindings.config->controller_preset = opts.controller_preset;
    if (res == ConfigResult::Confirmed || res == ConfigResult::Cancelled) {
        m_status = "Options updated";
        SelectTab(MenuTab::Items);
    }
}

MenuResult FieldMenu::Tick(u32 repeated, u32 pressed, MenuBindings& bindings) {
    if (!m_open) return MenuResult::Closed;
    if ((pressed & ENGINE_INPUT_CANCEL) != 0u && m_tab != MenuTab::Config) {
        m_open = false;
        return MenuResult::Closed;
    }
    if ((pressed & ENGINE_INPUT_NEXT) != 0u) {
        SelectTab(static_cast<MenuTab>((std::to_underlying(m_tab) + 1u) % kTabCount));
        return MenuResult::Active;
    }
    if ((pressed & ENGINE_INPUT_PREVIOUS) != 0u) {
        SelectTab(static_cast<MenuTab>((std::to_underlying(m_tab) + kTabCount - 1u) % kTabCount));
        return MenuResult::Active;
    }
    switch (m_tab) {
    case MenuTab::Items:
        TickItems(repeated, pressed, bindings);
        break;
    case MenuTab::Magic:
        TickMagic(repeated, pressed, bindings);
        break;
    case MenuTab::Equip:
        TickEquip(repeated, pressed, bindings);
        break;
    case MenuTab::Status:
        TickStatus(repeated, pressed, bindings);
        break;
    case MenuTab::Formation:
        TickFormation(repeated, pressed, bindings);
        break;
    case MenuTab::Switch:
        TickSwitch(repeated, pressed, bindings);
        break;
    case MenuTab::SkillNotes:
        TickSkillNotes(repeated, pressed, bindings);
        break;
    case MenuTab::Config:
        TickConfig(repeated, pressed, bindings);
        break;
    case MenuTab::Count:
        break;
    }
    return MenuResult::Active;
}

void FieldMenu::RenderItems(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                            const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.inventory == nullptr) return;
    const usize count = std::min(kMaxVisibleRows, bindings.inventory->stacks.size());
    for (usize i = 0u; i < count; ++i) {
        const auto& stack = bindings.inventory->stacks[i];
        const Item* it = FindItemForStack(bindings.content, stack.item_id);
        const f32 y = kContentY + 8.0f + static_cast<f32>(i) * kRowStepPx;
        if (i == m_row) DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
        const Str label = std::format("{}  x{}", it != nullptr ? it->name : std::format("Item {:X}", stack.item_id.hash),
                                      stack.quantity);
        DrawChromeText(out, canvas, 26.0f, y, kFontPx, label, i == m_row ? pal.accent : pal.text, 20u);
    }
    DrawChromeText(out, canvas, 180.0f, kContentY + 8.0f, kFontPx,
                   std::format("Zenny: {}", bindings.inventory->currency), pal.accent, 20u);
    DrawChromeText(out, canvas, 180.0f, kContentY + 24.0f, kFontPx, "[Y] Auto-Sort", pal.text, 20u);
}

void FieldMenu::RenderMagic(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                            const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.registry == nullptr) return;
    const entt::entity m = ActiveMember(bindings);
    const auto* prog = m != entt::null ? bindings.registry->try_get<MemberProgression>(m) : nullptr;
    if (prog == nullptr) return;
    const usize count = std::min(kMaxVisibleRows, prog->learned_abilities.size());
    for (usize i = 0u; i < count; ++i) {
        const Ability* ab = FindAbility(bindings.content, prog->learned_abilities[i]);
        const f32 y = kContentY + 8.0f + static_cast<f32>(i) * kRowStepPx;
        if (i == m_row) DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
        const Str line = ab != nullptr ? std::format("{}  {} AP", ab->name, ab->cost)
                                       : std::format("Spell #{}", prog->learned_abilities[i]);
        DrawChromeText(out, canvas, 26.0f, y, kFontPx, line, i == m_row ? pal.accent : pal.text, 20u);
    }
}

void FieldMenu::RenderEquip(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                            const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.registry == nullptr || bindings.inventory == nullptr) return;
    const entt::entity member = ActiveMember(bindings);
    if (member == entt::null) return;
    usize drawn = 0u;
    for (const auto& stack : bindings.inventory->stacks) {
        const Item* it = FindItemForStack(bindings.content, stack.item_id);
        if (it == nullptr || it->slot == 0u || drawn >= kMaxVisibleRows) continue;
        const f32 y = kContentY + 8.0f + static_cast<f32>(drawn) * kRowStepPx;
        if (drawn == m_row) {
            DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
            const auto d = PreviewEquipDelta(*bindings.registry, member, *it, it->slot, bindings.content);
            DrawChromeText(out, canvas, 180.0f, kContentY + 12.0f, kFontPx,
                           std::format("PWR {:+}", d.power), pal.text, 20u);
            DrawChromeText(out, canvas, 180.0f, kContentY + 26.0f, kFontPx,
                           std::format("DEF {:+}", d.defense), pal.text, 20u);
            DrawChromeText(out, canvas, 180.0f, kContentY + 40.0f, kFontPx,
                           std::format("AGL {:+}", d.agility), pal.text, 20u);
            DrawChromeText(out, canvas, 180.0f, kContentY + 54.0f, kFontPx,
                           std::format("INT {:+}", d.intelligence), pal.text, 20u);
            DrawChromeText(out, canvas, 180.0f, kContentY + 72.0f, kFontPx,
                           d.eligible ? "Eligible" : "Locked", pal.accent, 20u);
        }
        DrawChromeText(out, canvas, 26.0f, y, kFontPx, it->name, drawn == m_row ? pal.accent : pal.text, 20u);
        ++drawn;
    }
}

void FieldMenu::RenderStatus(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                             const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.registry == nullptr) return;
    const entt::entity m = ActiveMember(bindings);
    if (m == entt::null) return;
    const auto* res = bindings.registry->try_get<systems::ResolvedAttributes>(m);
    const auto* vit = bindings.registry->try_get<systems::Vitals>(m);
    const auto* prog = bindings.registry->try_get<MemberProgression>(m);
    const auto* master = bindings.registry->try_get<systems::MasterApprenticeship>(m);
    const auto* aff = bindings.registry->try_get<ElementalAffinity>(m);
    DrawChromeText(out, canvas, 18.0f, kContentY + 8.0f, 10.0f,
                   std::format("{}  Lv {}", MemberName(*bindings.registry, m), res != nullptr ? res->level : 1),
                   pal.accent, 20u);
    if (vit != nullptr && res != nullptr) {
        DrawChromeText(out, canvas, 18.0f, kContentY + 24.0f, kFontPx,
                       std::format("HP {}/{}  AP {}/{}", vit->hp, res->max_hp, vit->ap, res->max_ap), pal.text, 20u);
        DrawChromeText(out, canvas, 18.0f, kContentY + 38.0f, kFontPx,
                       std::format("PWR {}  DEF {}  AGL {}  INT {}", res->power, res->defense, res->agility,
                                   res->intelligence),
                       pal.text, 20u);
    }
    if (prog != nullptr) {
        DrawChromeText(out, canvas, 18.0f, kContentY + 54.0f, kFontPx,
                       std::format("EXP {}  Next {}", prog->exp, prog->exp_to_next), pal.text, 20u);
    }
    if (master != nullptr) {
        DrawChromeText(out, canvas, 18.0f, kContentY + 68.0f, kFontPx,
                       std::format("Master: {}", ResolveMasterName(bindings, master->current_master)), pal.accent, 20u);
    }
    if (aff != nullptr) {
        for (usize i = 0u; i < ElementalAffinity::kElementCount; ++i) {
            const f32 ex = 18.0f + static_cast<f32>(i % 3u) * 86.0f;
            const f32 ey = kContentY + 90.0f + static_cast<f32>(i / 3u) * 14.0f;
            DrawChromeText(out, canvas, ex, ey, kFontPx,
                           std::format("{} {}", kElementNames[i], aff->resistance[i]), pal.text, 20u);
        }
    }
}

void FieldMenu::RenderFormation(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                                const MenuBindings&) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    for (usize i = 0u; i < kFormationCount; ++i) {
        const auto& spec = FormationPresetTable::kPresets[i];
        const f32 y = kContentY + 10.0f + static_cast<f32>(i) * 18.0f;
        if (i == m_formation_index) DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
        DrawChromeText(out, canvas, 26.0f, y, kFontPx,
                       std::format("{}  (Def {})", spec.name, spec.defense_weight),
                       i == m_formation_index ? pal.accent : pal.text, 20u);
    }
}

void FieldMenu::RenderSwitch(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                             const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.registry == nullptr || bindings.roster == nullptr) return;
    DrawChromeText(out, canvas, 18.0f, kContentY + 8.0f, kFontPx, "Reserve Party", pal.accent, 20u);
    for (usize i = 0u; i < bindings.roster->reserve_members.size() && i < kMaxVisibleRows; ++i) {
        const f32 y = kContentY + 26.0f + static_cast<f32>(i) * kRowStepPx;
        if (i == m_row) DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
        DrawChromeText(out, canvas, 26.0f, y, kFontPx, MemberName(*bindings.registry, bindings.roster->reserve_members[i]),
                       i == m_row ? pal.accent : pal.text, 20u);
    }
}

void FieldMenu::RenderSkillNotes(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                                 const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.registry == nullptr || bindings.inventory == nullptr) return;
    const i64 ink = SkillInkCount(*bindings.inventory, bindings.content);
    DrawChromeText(out, canvas, 18.0f, kContentY + 8.0f, kFontPx, std::format("Skill Ink: {}", ink), pal.accent, 20u);
    const entt::entity m = ActiveMember(bindings);
    const auto* prog = m != entt::null ? bindings.registry->try_get<MemberProgression>(m) : nullptr;
    if (prog == nullptr) return;
    for (usize i = 0u; i < prog->learned_enemy_skills.size() && i < kMaxVisibleRows; ++i) {
        const u32 sid = prog->learned_enemy_skills[i];
        const Ability* ab = FindAbility(bindings.content, sid);
        const f32 y = kContentY + 26.0f + static_cast<f32>(i) * kRowStepPx;
        if (i == m_row) DrawChromeCursor(out, canvas, 14.0f, y, kFontPx, pal.accent, 22u);
        DrawChromeText(out, canvas, 26.0f, y, kFontPx,
                       ab != nullptr ? Str(ab->name) : std::format("Enemy Skill #{}", sid),
                       i == m_row ? pal.accent : pal.text, 20u);
    }
}

void FieldMenu::RenderConfig(ChromeDrawBuffer& out, const ViewportCanvas& canvas, WindowSkin skin,
                             const MenuBindings& bindings) const {
    const SkinPalette pal = LookupSkinPalette(skin);
    if (bindings.config == nullptr) return;
    DrawChromeText(out, canvas, 20.0f, kContentY + 12.0f, kFontPx,
                   std::format("Window Skin: {} {}", WindowPaletteName(bindings.config->window_style),
                               WindowFrameModeName(skin.mode)),
                   pal.text, 20u);
    DrawChromeText(out, canvas, 20.0f, kContentY + 28.0f, kFontPx,
                   std::format("Backdrop: {}", WindowBackdropName(bindings.config->window_clut)), pal.text, 20u);
    DrawChromeText(out, canvas, 20.0f, kContentY + 44.0f, kFontPx,
                   std::format("Sound: {}", bindings.config->mono_sound ? "Mono" : "Stereo"), pal.text, 20u);
    DrawChromeText(out, canvas, 20.0f, kContentY + 60.0f, kFontPx,
                   std::format("Autorun: {}", bindings.config->autorun ? "On" : "Off"), pal.text, 20u);
}

void FieldMenu::Render(ChromeDrawBuffer& out, const ViewportCanvas& canvas, const MenuBindings& bindings) const {
    if (!m_open) return;
    const WindowSkin skin = bindings.config != nullptr
                                ? SkinFromIndex(bindings.config->window_style, bindings.config->window_clut)
                                : WindowSkin{};
    const SkinPalette pal = LookupSkinPalette(skin);
    DrawChromeBackdrop(out, skin, canvas.width / std::max(0.25f, canvas.height), 4u);
    DrawChromeWindow(out, skin, canvas, {kOuterX, kOuterY, kOuterW, kOuterH}, 10u);
    DrawChromeTabs(out, skin, canvas, {kOuterX + 2.0f, kOuterY + 2.0f, kOuterW - 4.0f, kTabH}, kTabLabels,
                   std::to_underlying(m_tab), 12u);
    DrawChromeWindow(out, skin, canvas, {kOuterX + 4.0f, kContentY, kOuterW - 8.0f, kContentH}, 11u);
    switch (m_tab) {
    case MenuTab::Items:
        RenderItems(out, canvas, skin, bindings);
        break;
    case MenuTab::Magic:
        RenderMagic(out, canvas, skin, bindings);
        break;
    case MenuTab::Equip:
        RenderEquip(out, canvas, skin, bindings);
        break;
    case MenuTab::Status:
        RenderStatus(out, canvas, skin, bindings);
        break;
    case MenuTab::Formation:
        RenderFormation(out, canvas, skin, bindings);
        break;
    case MenuTab::Switch:
        RenderSwitch(out, canvas, skin, bindings);
        break;
    case MenuTab::SkillNotes:
        RenderSkillNotes(out, canvas, skin, bindings);
        break;
    case MenuTab::Config:
        RenderConfig(out, canvas, skin, bindings);
        break;
    case MenuTab::Count:
        break;
    }
    if (!m_status.empty()) {
        DrawChromeText(out, canvas, 18.0f, kFooterY, kFontPx, m_status, pal.accent, 20u);
    }
}

} // namespace bof3
