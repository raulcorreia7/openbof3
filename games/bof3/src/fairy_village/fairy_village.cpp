#include "fairy_village/fairy_village.hpp"

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace bof3::fairy_village {

namespace {

constexpr u32 kInitialRoomSlots = 12u;
constexpr usize kExpeditionSlots = 16u;
constexpr u32 kCultureStepDivisor = 25u;
constexpr u32 kDefaultBuildThreshold = 30u;
constexpr u32 kDefaultInnBaseFee = 20u;
constexpr u32 kInnFeePerLevel = 10u;
constexpr u32 kNumbersMaxTarget = 99u;
constexpr u32 kQuadLastVertexOffset = 3u;
constexpr u64 kFairyStatMaxBonus = 4u;
constexpr f32 kRecruitDefaultMood = 0.8f;
constexpr f32 kRecruitDefaultHunger = 0.2f;
constexpr f32 kMinFairyEnergy = 0.1f;
constexpr f32 kHuntEnergyDrain = 0.02f;
constexpr f32 kWorkEnergyDrain = 0.03f;
constexpr f32 kIdleEnergyRecover = 0.04f;
constexpr u32 kExpeditionStatWeight = 4u;
constexpr u32 kExpeditionMaxSuccessPct = 95u;
constexpr u32 kShopMaxCultureBonus = 6u;
constexpr u32 kAntiqueMaxCultureBonus = 5u;
constexpr u32 kWeaponItemBaseId = 100u;
constexpr u32 kAntiqueItemBaseId = 200u;
constexpr u32 kAntiqueCategory = 3u;
constexpr u32 kCopyDoublePriceThreshold = 500u;
constexpr u32 kRoomGridCols = 4u;
constexpr f32 kRoomCellStep = 3.0f;
constexpr f32 kRoomQuadSize = 2.4f;
constexpr usize kMaxFairySprites = 64u;
constexpr f32 kFairySpriteSpread = 0.4f;
constexpr f32 kFairySpriteOffsetZ = 1.2f;
constexpr openbof::Float2 kFairySpriteSize{0.6f, 0.8f};
constexpr openbof::ColorRGBA kFairySpriteTint{0.95f, 0.90f, 0.65f, 1.0f};
constexpr openbof::ColorRGBA kRoomColorEmpty{0.18f, 0.24f, 0.16f, 0.85f};
constexpr openbof::ColorRGBA kRoomColorInn{0.25f, 0.55f, 0.82f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorWeapon{0.72f, 0.30f, 0.25f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorItem{0.32f, 0.72f, 0.45f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorAntique{0.65f, 0.48f, 0.80f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorCopy{0.82f, 0.72f, 0.28f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorCasino{0.88f, 0.36f, 0.65f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorJukebox{0.30f, 0.78f, 0.82f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorExpeditions{0.80f, 0.56f, 0.24f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorScholar{0.55f, 0.60f, 0.85f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorGift{0.92f, 0.82f, 0.55f, 0.95f};
constexpr openbof::ColorRGBA kRoomColorFallback{0.2f, 0.2f, 0.2f, 1.0f};

[[nodiscard]] u32 ParseId(StrView text, u32 fallback) noexcept {
    u32 value = fallback;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), value);
    return res.ec == std::errc{} ? value : fallback;
}

[[nodiscard]] u32 NumberOr(const sim::PrototypeRecord& rec, StrView key, u32 fallback = 0u) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end() || it->second < 0.0) return fallback;
    return static_cast<u32>(std::llround(it->second));
}

[[nodiscard]] Str StringOr(const sim::PrototypeRecord& rec, StrView key, StrView fallback = {}) {
    const auto it = rec.strings.find(Str{key});
    return it != rec.strings.end() ? it->second : Str{fallback};
}

void PushQuad(FairyRenderBatch& out, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, openbof::ColorRGBA col) {
    const u32 base = static_cast<u32>(out.vertices.size());
    constexpr openbof::Float3 kUp{0.0f, 1.0f, 0.0f};
    out.vertices.push_back({{p0.x, p0.y, p0.z}, {0.0f, 0.0f}, col, kUp});
    out.vertices.push_back({{p1.x, p1.y, p1.z}, {1.0f, 0.0f}, col, kUp});
    out.vertices.push_back({{p2.x, p2.y, p2.z}, {1.0f, 1.0f}, col, kUp});
    out.vertices.push_back({{p3.x, p3.y, p3.z}, {0.0f, 1.0f}, col, kUp});
    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 1u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + kQuadLastVertexOffset);
}

[[nodiscard]] openbof::ColorRGBA RoomColor(RoomKind kind) noexcept {
    switch (kind) {
    case RoomKind::Empty:
        return kRoomColorEmpty;
    case RoomKind::Inn:
        return kRoomColorInn;
    case RoomKind::WeaponShop:
        return kRoomColorWeapon;
    case RoomKind::ItemShop:
        return kRoomColorItem;
    case RoomKind::AntiqueShop:
        return kRoomColorAntique;
    case RoomKind::CopyShop:
        return kRoomColorCopy;
    case RoomKind::Casino:
        return kRoomColorCasino;
    case RoomKind::Jukebox:
        return kRoomColorJukebox;
    case RoomKind::Expeditions:
        return kRoomColorExpeditions;
    case RoomKind::Scholar:
        return kRoomColorScholar;
    case RoomKind::FortuneGift:
        return kRoomColorGift;
    }
    return kRoomColorFallback;
}

} // namespace

FairyVillage::FairyVillage() {
    InitZones();
}

void FairyVillage::InitZones() {
    m_rooms.clear();
    m_rooms.reserve(kInitialRoomSlots);
    for (u32 i = 0u; i < kInitialRoomSlots; ++i) {
        m_rooms.push_back(VillageRoom{
            .index = i,
            .zone = static_cast<u8>(i % kVillageZoneCount),
            .kind = RoomKind::Empty,
            .level = 1u,
            .style = 0u,
            .built = false,
        });
    }
}

void FairyVillage::Reset(u64 seed) {
    m_rng.Reseed(seed);
    m_food_stock = kInitialFoodStock;
    m_uncleared_lots = kInitialUnclearedLots;
    m_build_progress = 0u;
    m_culture = 1u;
    m_total_battles = 0u;
    m_jukebox_track = 0u;
    m_active_expeditions.clear();
    m_copy_orders.clear();
    for (auto& g : m_gifts) g.claimed = false;
    for (auto& f : m_roster) {
        f.job = FairyJob::Idle;
        f.assigned_room = 0u;
        f.mood = kDefaultFairyMood;
        f.hunger = kDefaultFairyHunger;
        f.energy = 1.0f;
    }
    InitZones();
}

void FairyVillage::LoadFromContent(const GameContent& content) {
    LoadFromCatalog(content.catalog);
}

void FairyVillage::LoadFromCatalog(const sim::PrototypeDb& catalog) {
    if (catalog.Count("fairy") > 0u) LoadFairies(catalog);
    if (catalog.Count("expedition") > 0u) LoadExpeditions(catalog);
    if (catalog.Count("village_gift") > 0u) LoadGifts(catalog);
    if (catalog.Count("numbers_prize") > 0u) LoadNumbersPrizes(catalog);
    if (catalog.Count("village_menu") > 0u) {
        m_menu_labels.clear();
        for (const auto& id : catalog.Ids("village_menu")) {
            if (const auto* rec = catalog.find("village_menu", id)) {
                m_menu_labels.push_back(StringOr(*rec, "name", id));
            }
        }
    }
}

void FairyVillage::LoadFairies(const sim::PrototypeDb& catalog) {
    m_roster.clear();
    m_next_fairy_id = 0u;
    const auto ids = catalog.Ids("fairy");
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("fairy", id_str);
        if (rec == nullptr) continue;
        const u32 fid = ParseId(id_str, m_next_fairy_id);
        m_roster.push_back(FairyMember{
            .id = fid,
            .name = StringOr(*rec, "name", "Fairy"),
            .hunting = static_cast<u8>(NumberOr(*rec, "hunting", 1u)),
            .strength = static_cast<u8>(NumberOr(*rec, "strength", 1u)),
            .business = static_cast<u8>(NumberOr(*rec, "business", 1u)),
            .intelligence = static_cast<u8>(NumberOr(*rec, "intelligence", 1u)),
            .mood = kDefaultFairyMood,
            .hunger = kDefaultFairyHunger,
            .energy = 1.0f,
            .job = FairyJob::Idle,
            .assigned_room = 0u,
            .recruited = true,
        });
        m_next_fairy_id = std::max(m_next_fairy_id, fid + 1u);
    }
    std::ranges::sort(m_roster, [](const FairyMember& a, const FairyMember& b) { return a.id < b.id; });
}

void FairyVillage::LoadExpeditions(const sim::PrototypeDb& catalog) {
    m_expedition_tables.clear();
    for (const auto& id_str : catalog.Ids("expedition")) {
        const auto* rec = catalog.find("expedition", id_str);
        if (rec == nullptr) continue;
        ExpeditionTable tbl{};
        tbl.tier = static_cast<u8>(ParseId(id_str, 0u));
        for (usize slot = 0u; slot < kExpeditionSlots; ++slot) {
            const Str item_key = "item_" + std::to_string(slot);
            const Str cat_key = "category_" + std::to_string(slot);
            if (!rec->numbers.contains(item_key)) continue;
            tbl.loot.push_back(RewardItem{
                .item_id = NumberOr(*rec, item_key, 0u),
                .category = NumberOr(*rec, cat_key, 0u),
            });
        }
        m_expedition_tables.push_back(std::move(tbl));
    }
    std::ranges::sort(m_expedition_tables,
                      [](const ExpeditionTable& a, const ExpeditionTable& b) { return a.tier < b.tier; });
}

void FairyVillage::LoadGifts(const sim::PrototypeDb& catalog) {
    m_gifts.clear();
    for (const auto& id_str : catalog.Ids("village_gift")) {
        const auto* rec = catalog.find("village_gift", id_str);
        if (rec == nullptr) continue;
        m_gifts.push_back(VillageGift{
            .id = ParseId(id_str, 0u),
            .threshold_battles = NumberOr(*rec, "threshold", 0u),
            .reward =
                RewardItem{
                    .item_id = NumberOr(*rec, "item", 0u),
                    .category = NumberOr(*rec, "category", 0u),
                },
            .claimed = false,
        });
    }
    std::ranges::sort(m_gifts, [](const VillageGift& a, const VillageGift& b) { return a.id < b.id; });
}

void FairyVillage::LoadNumbersPrizes(const sim::PrototypeDb& catalog) {
    m_numbers_prizes.clear();
    for (const auto& id_str : catalog.Ids("numbers_prize")) {
        const auto* rec = catalog.find("numbers_prize", id_str);
        if (rec == nullptr) continue;
        m_numbers_prizes.push_back(RewardItem{
            .item_id = NumberOr(*rec, "item", 0u),
            .category = NumberOr(*rec, "category", 0u),
        });
    }
}

bool FairyVillage::RecruitFairy(FairyMember member) {
    if (m_vanilla_caps && m_roster.size() >= kRetailVillageRosterCap) return false;
    if (member.id == 0u && !m_roster.empty()) member.id = m_next_fairy_id;
    m_next_fairy_id = std::max(m_next_fairy_id, member.id + 1u);
    m_roster.push_back(std::move(member));
    return true;
}

u32 FairyVillage::GrowPopulation(u32 count, StrView name_prefix) {
    u32 added = 0u;
    const usize template_count = m_roster.size();
    for (u32 i = 0u; i < count; ++i) {
        if (m_vanilla_caps && m_roster.size() >= kRetailVillageRosterCap) break;
        const u32 id = m_next_fairy_id;
        Str name;
        if (!name_prefix.empty()) {
            name = Str{name_prefix} + std::to_string(id);
        } else if (template_count > 0u) {
            name = m_roster[static_cast<usize>(i) % template_count].name;
        }
        FairyMember member{
            .id = id,
            .name = std::move(name),
            .hunting = static_cast<u8>(1u + m_rng.Range(0u, kFairyStatMaxBonus)),
            .strength = static_cast<u8>(1u + m_rng.Range(0u, kFairyStatMaxBonus)),
            .business = static_cast<u8>(1u + m_rng.Range(0u, kFairyStatMaxBonus)),
            .intelligence = static_cast<u8>(1u + m_rng.Range(0u, kFairyStatMaxBonus)),
            .mood = kRecruitDefaultMood,
            .hunger = kRecruitDefaultHunger,
            .energy = 1.0f,
            .job = FairyJob::Idle,
            .assigned_room = 0u,
            .recruited = true,
        };
        m_roster.push_back(std::move(member));
        ++m_next_fairy_id;
        ++added;
    }
    return added;
}

bool FairyVillage::AssignJob(u32 fairy_id, FairyJob job, u32 room_index, sim::EventBus* events, AudioCueRing* cues) {
    FairyMember* fairy = FindFairyMut(fairy_id);
    if (fairy == nullptr) return false;
    if (job == FairyJob::RoomWork && FindRoom(room_index) == nullptr) return false;
    fairy->job = job;
    fairy->assigned_room = room_index;
    EmitAudioCue(events, cues, AudioCueKind::MenuConfirm, fairy_id);
    if (events != nullptr) events->Emit<FairyAssigned>(fairy_id, static_cast<u32>(job));
    return true;
}

bool FairyVillage::BuildRoom(u32 room_index, RoomKind kind, u32 style) {
    VillageRoom* room = FindRoomMut(room_index);
    if (room == nullptr) return false;
    room->kind = kind;
    room->style = style;
    room->built = (kind != RoomKind::Empty);
    if (room->built) ++m_culture;
    return true;
}

void FairyVillage::StepTicks(u32 ticks, sim::EventBus*, AudioCueRing* cues, const sim::RulePipelineRegistry* rules) {
    if (ticks == 0u) return;
    StepWorkPower(ticks, rules);
    StepExpeditions(ticks, cues);
    StepCopyOrders(ticks);
}

void FairyVillage::AdvanceBattles(u32 count) {
    m_total_battles += count;
    for (auto& order : m_copy_orders) {
        if (order.ready) continue;
        order.ticks_remaining = order.ticks_remaining > count ? (order.ticks_remaining - count) : 0u;
        if (order.ticks_remaining == 0u) order.ready = true;
    }
}

void FairyVillage::StepWorkPower(u32 ticks, const sim::RulePipelineRegistry* rules) {
    u32 hunt_power = 0u;
    u32 clear_power = 0u;
    u32 build_power = 0u;
    for (auto& f : m_roster) {
        if (f.job == FairyJob::Hunt) {
            hunt_power += f.hunting;
            f.energy = std::max(kMinFairyEnergy, f.energy - kHuntEnergyDrain * static_cast<f32>(ticks));
        } else if (f.job == FairyJob::Clear) {
            clear_power += f.strength;
            f.energy = std::max(kMinFairyEnergy, f.energy - kWorkEnergyDrain * static_cast<f32>(ticks));
        } else if (f.job == FairyJob::Build) {
            build_power += f.strength + f.intelligence / 2u;
            f.energy = std::max(kMinFairyEnergy, f.energy - kWorkEnergyDrain * static_cast<f32>(ticks));
        } else {
            f.energy = std::min(1.0f, f.energy + kIdleEnergyRecover * static_cast<f32>(ticks));
        }
    }
    const u32 food_gain = static_cast<u32>(
        std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateFairyGrowth(
                             rules, static_cast<f64>(hunt_power * ticks), "food", m_culture, m_roster.size())))));
    const u32 cleared = static_cast<u32>(
        std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateFairyGrowth(
                             rules, static_cast<f64>(clear_power * ticks), "clear", m_culture, m_roster.size())))));
    const u32 build_gain = static_cast<u32>(
        std::max<i64>(0, static_cast<i64>(std::llround(scripting::EvaluateFairyGrowth(
                             rules, static_cast<f64>(build_power * ticks), "build", m_culture, m_roster.size())))));
    m_food_stock += food_gain;
    m_uncleared_lots = cleared >= m_uncleared_lots ? 0u : (m_uncleared_lots - cleared);
    m_build_progress += build_gain;
    m_culture = std::max<u32>(1u, 1u + m_build_progress / kCultureStepDivisor);
    if (m_build_progress >= kDefaultBuildThreshold) {
        for (auto& room : m_rooms) {
            if (!room.built && room.kind != RoomKind::Empty) {
                room.built = true;
                break;
            }
        }
    }
}

void FairyVillage::StepExpeditions(u32 ticks, AudioCueRing* cues) {
    for (auto& exp : m_active_expeditions) {
        if (exp.completed) continue;
        exp.ticks_remaining = exp.ticks_remaining > ticks ? (exp.ticks_remaining - ticks) : 0u;
        if (exp.ticks_remaining > 0u) continue;
        exp.completed = true;
        const FairyMember* fairy = FindFairy(exp.fairy_id);
        const u32 bonus = fairy != nullptr ? (fairy->hunting + fairy->intelligence) * kExpeditionStatWeight : 0u;
        const u32 threshold = ExpeditionThreshold(exp.tier);
        const i32 pct = static_cast<i32>(std::min<u32>(kExpeditionMaxSuccessPct, threshold + bonus));
        exp.succeeded = m_rng.RollPercent(pct, true);
        if (exp.succeeded) {
            if (const ExpeditionTable* tbl = FindExpeditionTable(exp.tier); tbl != nullptr && !tbl->loot.empty()) {
                const auto pick = static_cast<usize>(m_rng.Range(0u, tbl->loot.size() - 1u));
                exp.reward = tbl->loot[pick];
            }
            EmitAudioCue(nullptr, cues, AudioCueKind::BattleVictory, exp.reward.item_id);
        }
        if (FairyMember* mut = FindFairyMut(exp.fairy_id)) mut->job = FairyJob::Idle;
    }
}

void FairyVillage::StepCopyOrders(u32 ticks) {
    for (auto& order : m_copy_orders) {
        if (order.ready) continue;
        order.ticks_remaining = order.ticks_remaining > ticks ? (order.ticks_remaining - ticks) : 0u;
        if (order.ticks_remaining == 0u) order.ready = true;
    }
}

bool FairyVillage::RestAtInn(u32 room_index, i64* out_fee) {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::Inn || !room->built) return false;
    for (auto& f : m_roster) {
        f.energy = 1.0f;
        f.mood = 1.0f;
        f.hunger = 0.0f;
    }
    if (out_fee != nullptr) {
        *out_fee =
            static_cast<i64>(kDefaultInnBaseFee) + static_cast<i64>(room->level) * static_cast<i64>(kInnFeePerLevel);
    }
    return true;
}

std::vector<RewardItem> FairyVillage::WeaponShopStock(u32 room_index) const {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::WeaponShop || !room->built) return {};
    const u32 count = 2u + std::min<u32>(m_culture, kShopMaxCultureBonus);
    std::vector<RewardItem> stock;
    stock.reserve(count);
    for (u32 i = 0u; i < count; ++i) stock.push_back(RewardItem{.item_id = kWeaponItemBaseId + i, .category = 1u});
    return stock;
}

std::vector<RewardItem> FairyVillage::ItemShopStock(u32 room_index) const {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::ItemShop || !room->built) return {};
    const u32 count = 2u + std::min<u32>(m_culture, kShopMaxCultureBonus);
    std::vector<RewardItem> stock;
    stock.reserve(count);
    for (u32 i = 0u; i < count; ++i) stock.push_back(RewardItem{.item_id = 1u + i, .category = 0u});
    return stock;
}

std::vector<RewardItem> FairyVillage::AntiqueShopStock(u32 room_index) const {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::AntiqueShop || !room->built) return {};
    const u32 count = 1u + std::min<u32>(m_culture / 2u, kAntiqueMaxCultureBonus);
    std::vector<RewardItem> stock;
    stock.reserve(count);
    for (u32 i = 0u; i < count; ++i) {
        stock.push_back(RewardItem{.item_id = kAntiqueItemBaseId + i, .category = kAntiqueCategory});
    }
    return stock;
}

bool FairyVillage::SubmitCopyOrder(u32 room_index, u32 item_id, u32 item_price, u32 duration_ticks) {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::CopyShop || !room->built) return false;
    const u32 copies = item_price < kCopyDoublePriceThreshold ? 2u : 1u;
    m_copy_orders.push_back(CopyOrder{
        .room_index = room_index,
        .item_id = item_id,
        .item_price = item_price,
        .ticks_remaining = duration_ticks,
        .copies = copies,
        .ready = duration_ticks == 0u,
    });
    return true;
}

Opt<CopyOrder> FairyVillage::CollectCopyOrder(u32 room_index, systems::Inventory* inventory) {
    for (auto it = m_copy_orders.begin(); it != m_copy_orders.end(); ++it) {
        if (it->room_index != room_index || !it->ready) continue;
        const CopyOrder collected = *it;
        m_copy_orders.erase(it);
        if (inventory != nullptr) {
            const Str item_key = "item_" + std::to_string(collected.item_id);
            (void)systems::AddStack(*inventory, core::StrID{item_key}, static_cast<i64>(collected.copies));
        }
        return collected;
    }
    return {};
}

NumbersResult FairyVillage::PlayNumbersGame(u32 room_index, u32 guess, u32 difficulty, bool use_override,
                                            u32 target_override) {
    NumbersResult out{.won = false, .guess = guess, .target = 0u, .prize = {}};
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::Casino || !room->built) return out;
    out.target = use_override ? target_override : static_cast<u32>(m_rng.Range(0u, kNumbersMaxTarget));
    out.won = (guess == out.target);
    if (out.won && !m_numbers_prizes.empty()) {
        const usize base = difficulty > 0u ? (m_numbers_prizes.size() / 2u) : 0u;
        const usize idx =
            (base + (guess % std::max<usize>(1u, m_numbers_prizes.size() / 2u))) % m_numbers_prizes.size();
        out.prize = m_numbers_prizes[idx];
    }
    return out;
}

bool FairyVillage::SelectJukeboxTrack(u32 room_index, u32 track_id) {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::Jukebox || !room->built) return false;
    m_jukebox_track = track_id;
    return true;
}

bool FairyVillage::LaunchExpedition(u32 fairy_id, ExpeditionTier tier, u32 duration_ticks) {
    FairyMember* fairy = FindFairyMut(fairy_id);
    if (fairy == nullptr) return false;
    bool has_explorer_room = false;
    for (const auto& r : m_rooms) {
        if (r.kind == RoomKind::Expeditions && r.built) {
            has_explorer_room = true;
            break;
        }
    }
    if (!has_explorer_room) return false;
    fairy->job = FairyJob::RoomWork;
    m_active_expeditions.push_back(ActiveExpedition{
        .fairy_id = fairy_id,
        .tier = tier,
        .ticks_remaining = duration_ticks,
        .completed = false,
        .succeeded = false,
        .reward = {},
    });
    return true;
}

Str FairyVillage::ConsultScholar(u32 room_index) const {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::Scholar || !room->built) return {};
    return "Culture " + std::to_string(m_culture) + " | Fairies " + std::to_string(m_roster.size()) + " | Food " +
           std::to_string(m_food_stock);
}

Opt<RewardItem> FairyVillage::ClaimFortuneGift(u32 room_index, systems::Inventory* inventory) {
    const VillageRoom* room = FindRoom(room_index);
    if (room == nullptr || room->kind != RoomKind::FortuneGift || !room->built) return {};
    for (auto& gift : m_gifts) {
        if (!gift.claimed && m_total_battles >= gift.threshold_battles) {
            gift.claimed = true;
            if (inventory != nullptr) {
                const Str item_key = "item_" + std::to_string(gift.reward.item_id);
                (void)systems::AddStack(*inventory, core::StrID{item_key}, 1);
            }
            return gift.reward;
        }
    }
    return {};
}

void FairyVillage::BuildRender(FairyRenderBatch& out) const {
    out.Clear();
    for (const auto& room : m_rooms) {
        const u32 index_start = static_cast<u32>(out.indices.size());
        const u32 grid_col = room.index % kRoomGridCols;
        const u32 grid_row = room.index / kRoomGridCols;
        const f32 col_x = static_cast<f32>(grid_col) * kRoomCellStep;
        const f32 row_z = static_cast<f32>(grid_row) * kRoomCellStep;
        PushQuad(out, {col_x, 0.0f, row_z}, {col_x + kRoomQuadSize, 0.0f, row_z},
                 {col_x + kRoomQuadSize, 0.0f, row_z + kRoomQuadSize}, {col_x, 0.0f, row_z + kRoomQuadSize},
                 RoomColor(room.kind));
        out.meshes.push_back(openbof::MeshDraw{
            out.vertices.data(),
            out.vertices.size(),
            out.indices.data() + index_start,
            out.indices.size() - index_start,
            kRoomTextureId,
            0u,
            1u,
            openbof::kBlendAlpha,
            true,
            true,
            false,
            false,
        });
    }
    const usize sprite_cap = std::min<usize>(m_roster.size(), kMaxFairySprites);
    for (usize i = 0u; i < sprite_cap; ++i) {
        const auto& f = m_roster[i];
        const u32 room_col = f.assigned_room % kRoomGridCols;
        const u32 room_row = f.assigned_room / kRoomGridCols;
        const f32 rx = static_cast<f32>(room_col) * kRoomCellStep + 0.5f +
                       static_cast<f32>(i % kRoomGridCols) * kFairySpriteSpread;
        const f32 rz = static_cast<f32>(room_row) * kRoomCellStep + kFairySpriteOffsetZ;
        out.sprites.push_back(openbof::SpriteDraw{
            {rx, 0.5f, rz},
            kFairySpriteSize,
            {0.5f, 1.0f},
            {0.0f, 0.0f},
            {1.0f, 1.0f},
            kFairySpriteTint,
            kFairyTextureId,
            0u,
            2u,
            openbof::kBlendAlpha,
            true,
            false,
            true,
            false,
            false,
        });
    }
}

void FairyVillage::SubmitRender(const openbof::HostServiceTable* services, FairyRenderBatch& scratch) const {
    if (!openbof::SupportsRender(services)) return;
    BuildRender(scratch);
    if (!scratch.meshes.empty()) {
        (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
    }
    if (!scratch.sprites.empty()) {
        (void)services->render->draw_sprites(services->host, scratch.sprites.data(), scratch.sprites.size());
    }
}

const FairyMember* FairyVillage::FindFairy(u32 fairy_id) const noexcept {
    for (const auto& f : m_roster) {
        if (f.id == fairy_id) return &f;
    }
    return nullptr;
}

FairyMember* FairyVillage::FindFairyMut(u32 fairy_id) noexcept {
    for (auto& f : m_roster) {
        if (f.id == fairy_id) return &f;
    }
    return nullptr;
}

const VillageRoom* FairyVillage::FindRoom(u32 room_index) const noexcept {
    for (const auto& r : m_rooms) {
        if (r.index == room_index) return &r;
    }
    return nullptr;
}

VillageRoom* FairyVillage::FindRoomMut(u32 room_index) noexcept {
    for (auto& r : m_rooms) {
        if (r.index == room_index) return &r;
    }
    return nullptr;
}

const ExpeditionTable* FairyVillage::FindExpeditionTable(ExpeditionTier tier) const noexcept {
    for (const auto& t : m_expedition_tables) {
        if (t.tier == static_cast<u8>(tier)) return &t;
    }
    return nullptr;
}

u32 FairyVillage::ExpeditionThreshold(ExpeditionTier tier) noexcept {
    switch (tier) {
    case ExpeditionTier::Daytrip:
        return kDaytripSuccessThreshold;
    case ExpeditionTier::Nearby:
        return kNearbySuccessThreshold;
    case ExpeditionTier::Distant:
        return kDistantSuccessThreshold;
    }
    return kDaytripSuccessThreshold;
}

} // namespace bof3::fairy_village
