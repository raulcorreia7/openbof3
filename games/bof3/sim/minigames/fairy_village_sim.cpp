#include <bof3/sim/minigames/fairy_village_sim.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace bof3::sim_minigames {

namespace {

using ::core::f64;
using ::core::StrView;
using ::core::literals::operator""_id;

constexpr u8 kItemCategoryItem = 0u;
constexpr u8 kItemCategoryWeapon = 1u;
constexpr u8 kItemCategoryArmor = 2u;
constexpr u8 kItemCategoryAccessory = 3u;

constexpr u32 kFirstExtraRoomJob = std::to_underlying(FairyJobCode::Build) + 1u;
constexpr u32 kRollLimit = std::numeric_limits<u8>::max() + 1u;
constexpr u32 kPercent = 100u;
constexpr u32 kPercentRollMask = 0x7Fu;
constexpr u32 kArchetypeMask = 0x3Fu;
constexpr u8 kInitialMusicLevel = 5u;
constexpr u8 kExplorerEmptyHanded = 3u;
constexpr u8 kExplorerHasReward = 2u;
constexpr u8 kCopyCategoryMask = 0x0Fu;
constexpr u8 kCopyPending = 0x10u;
constexpr u8 kCopySuccess = 0x20u;
constexpr u8 kCopyReturned = 0x30u;
constexpr u8 kCopyBroken = 0x40u;
constexpr u32 kCardCount = CasinoHighLowResult{}.cards.size();
constexpr u32 kCardMask = 0x0Fu;
enum VillageTimer : u8 { Join = 1u, Loss, Food, Culture, Research };
enum UpdateType : u8 {
    MerchantUpdate = 0u,
    MusicUpdate = 1u,
    ExplorerUpdate = 2u,
    CopyUpdate = 3u,
    ResearchUpdate = 6u,
    CultureUpdate = 7u
};

// The explorer subtracts a full percent range on overflow. Copy jobs subtract the excess range instead.
u32 ExplorerRoll(sim_rules::DeterministicRng& rng) noexcept {
    const u32 roll = static_cast<u32>(rng.NextRand()) & kPercentRollMask;
    return roll > kPercent ? roll - kPercent : roll;
}

i32 CopyRoll(sim_rules::DeterministicRng& rng) noexcept {
    constexpr u32 kExcess = kPercentRollMask + 1u - kPercent;
    const u32 roll = static_cast<u32>(rng.NextRand()) & kPercentRollMask;
    return static_cast<i32>(roll > kPercent ? roll - kExcess : roll);
}

u32 RollCardValue(u32 limit, sim_rules::DeterministicRng& rng) noexcept {
    if (limit == 0u) return 0u;
    for (u32 tries = 0u; tries < kRollLimit; ++tries) {
        const u32 r = static_cast<u32>(rng.NextRand()) & kCardMask;
        if (r != 0u && r <= limit) return r;
    }
    return 1u;
}

} // namespace

// Exact 60 retail fairy archetypes matching g_Fairies in commu00/00/fairy_events.c.
const std::array<FairyArchetype, kFairyArchetypeCount> kFairyArchetypes{{
    {{"Palce"}, {3u, 2u, 2u, 3u}}, {{"Serow"}, {0u, 1u, 2u, 5u}}, {{"Candy"}, {4u, 4u, 1u, 1u}},
    {{"Jill"}, {2u, 2u, 5u, 0u}},  {{"Chao"}, {4u, 2u, 1u, 3u}},  {{"Pao"}, {5u, 4u, 0u, 0u}},
    {{"Jaluc"}, {2u, 3u, 4u, 3u}}, {{"Dolia"}, {1u, 0u, 3u, 0u}}, {{"Verne"}, {2u, 2u, 2u, 2u}},
    {{"Pooch"}, {0u, 5u, 2u, 4u}}, {{"Quin"}, {4u, 5u, 4u, 5u}},  {{"Coo"}, {3u, 3u, 4u, 3u}},
    {{"Alto"}, {3u, 2u, 0u, 0u}},  {{"Soap"}, {1u, 0u, 1u, 1u}},  {{"Tenor"}, {2u, 5u, 2u, 2u}},
    {{"Bass"}, {2u, 2u, 4u, 4u}},  {{"Pasta"}, {4u, 5u, 4u, 0u}}, {{"Chip"}, {0u, 5u, 2u, 4u}},
    {{"Pan"}, {0u, 2u, 0u, 4u}},   {{"Kalen"}, {3u, 1u, 3u, 4u}}, {{"Delta"}, {2u, 4u, 1u, 1u}},
    {{"Popo"}, {3u, 3u, 3u, 3u}},  {{"Green"}, {1u, 0u, 0u, 5u}}, {{"Pinky"}, {5u, 1u, 2u, 2u}},
    {{"Silvy"}, {2u, 3u, 4u, 2u}}, {{"Spice"}, {0u, 4u, 0u, 0u}}, {{"Marin"}, {3u, 3u, 2u, 2u}},
    {{"Alpha"}, {5u, 3u, 5u, 5u}}, {{"Wink"}, {2u, 4u, 2u, 2u}},  {{"Comet"}, {5u, 5u, 0u, 0u}},
    {{"Lily"}, {2u, 4u, 5u, 0u}},  {{"Lemon"}, {1u, 3u, 0u, 4u}}, {{"Moon"}, {5u, 4u, 0u, 4u}},
    {{"Chirp"}, {3u, 1u, 3u, 2u}}, {{"Apple"}, {0u, 0u, 5u, 3u}}, {{"Tulip"}, {5u, 2u, 3u, 3u}},
    {{"Rose"}, {2u, 5u, 1u, 1u}},  {{"Mint"}, {1u, 2u, 4u, 2u}},  {{"Olive"}, {5u, 0u, 0u, 2u}},
    {{"Pear"}, {3u, 3u, 3u, 3u}},  {{"Sloth"}, {1u, 0u, 4u, 5u}}, {{"Grape"}, {2u, 3u, 4u, 5u}},
    {{"Melon"}, {5u, 4u, 3u, 2u}}, {{"Spitz"}, {3u, 0u, 3u, 0u}}, {{"Berry"}, {1u, 1u, 2u, 2u}},
    {{"Wolke"}, {3u, 2u, 4u, 2u}}, {{"Frau"}, {0u, 0u, 3u, 0u}},  {{"Vogel"}, {2u, 5u, 5u, 1u}},
    {{"Sonia"}, {3u, 1u, 2u, 4u}}, {{"Wald"}, {2u, 3u, 2u, 0u}},  {{"Rebe"}, {4u, 2u, 0u, 3u}},
    {{"Yip"}, {5u, 2u, 2u, 5u}},   {{"Scat"}, {2u, 2u, 3u, 2u}},  {{"Pfau"}, {5u, 3u, 5u, 5u}},
    {{"Dr>K"}, {1u, 0u, 0u, 2u}},  {{"Apfel"}, {5u, 3u, 1u, 4u}}, {{"Mr>Q"}, {2u, 4u, 2u, 4u}},
    {{"Ein"}, {0u, 5u, 0u, 5u}},   {{"Zwei"}, {3u, 3u, 0u, 5u}},  {{"Drei"}, {2u, 4u, 5u, 0u}},
}};

const std::array<u16, kFairyCultureThresholdCount> kFairyCultureThresholds{{
    15u,
    18u,
    21u,
    24u,
    27u,
    30u,
    40u,
}};

const std::array<u8, kFairyJobProgressCapCount> kFairyJobProgressCaps{{
    0u,
    0u,
    0u,
    1u,
    2u,
    3u,
    4u,
    5u,
    6u,
    7u,
    0u,
    0u,
    0u,
}};

const std::array<FairyCopyClassSpec, kFairyCopyClassCount> kFairyCopyClasses{{
    {100u, 10u, 60u},
    {300u, 12u, 50u},
    {500u, 14u, 40u},
    {1000u, 16u, 35u},
    {3000u, 18u, 30u},
    {10000u, 20u, 25u},
    {30000u, 22u, 20u},
    {0xFFFFu, 24u, 10u},
}};

const std::array<FairyCopyOutcomeSpec, kFairyCopyOutcomeCount> kFairyCopyOutcomes{{
    {0x005Eu, 0xFFFFu, 0u},
    {0x0064u, 0xFFFFu, 0u},
    {0x0065u, 0x0066u, 2u},
    {0x0067u, 0x00D6u, 1u},
    {0x0068u, 0x00D7u, 1u},
}};

const std::array<u8, kFairyMusicLevelCapCount> kFairyMusicLevelCaps{{
    8u,
    13u,
    17u,
    21u,
    25u,
    29u,
    33u,
    39u,
}};

const std::array<u8, kFairyConstructionCount> kFairyConstructionThresholds{{
    0x14u,
    0x14u,
    0x14u,
    0x28u,
    0x14u,
    0x14u,
    0x3Cu,
    0x14u,
    0x14u,
    0x14u,
    0x0Du,
    0x00u,
}};

const std::array<u8, kFairyConstructionCount> kFairyAreaRoomLimits{{
    1u,
    1u,
    2u,
    3u,
    3u,
    4u,
    5u,
    5u,
    6u,
    7u,
    8u,
    0u,
}};

const std::array<u8, kFairyExploreTripCount> kFairyExploreSuccessRolls{{65u, 55u, 15u}};

const std::array<FairyExploreRollSpec, kFairyExploreTripCount> kFairyExploreRewardRolls{{
    {65u, {30u, 5u, 100u}},
    {55u, {25u, 20u, 100u}},
    {25u, {30u, 30u, 15u}},
}};

// Exact 20 gift shop entries matching g_FairyGifts in commu00/00/fairy_jobs.c.
const std::array<FairyGiftSpec, kFairyGiftCount> kFairyGifts{{
    {1u, 3u, kItemCategoryItem},         // Healing Herb
    {2u, 10u, kItemCategoryItem},        // Antidote
    {4u, 4u, kItemCategoryItem},         // Vitamin
    {7u, 30u, kItemCategoryItem},        // Fish Head
    {8u, 4u, kItemCategoryItem},         // Vitamin
    {11u, 13u, kItemCategoryItem},       // Panacea
    {16u, 5u, kItemCategoryItem},        // Multivitamin
    {21u, 21u, kItemCategoryItem},       // Firecracker
    {26u, 22u, kItemCategoryItem},       // Icicle
    {31u, 25u, kItemCategoryItem},       // Life Shard
    {41u, 26u, kItemCategoryItem},       // Magic Shard
    {51u, 27u, kItemCategoryItem},       // Power Food
    {61u, 28u, kItemCategoryItem},       // Protein
    {71u, 29u, kItemCategoryItem},       // Swallow Eye
    {77u, 27u, kItemCategoryAccessory},  // Coupons
    {78u, 29u, kItemCategoryItem},       // Swallow Eye
    {81u, 30u, kItemCategoryItem},       // Fish Head
    {91u, 8u, kItemCategoryItem},        // Wisdom Fruit
    {201u, 25u, kItemCategoryAccessory}, // Shaman's Ring
    {500u, 26u, kItemCategoryAccessory}, // Spirit Ring
}};

// Exact 48 exploration rewards matching g_FairyExploreRewards in commu00/00/fairy_events.c.
const std::array<FairyExploreRewardSpec, kFairyExploreRewardCount> kFairyExploreRewards{{
    {43u, kItemCategoryItem},      {43u, kItemCategoryItem},      {44u, kItemCategoryItem},
    {44u, kItemCategoryItem},      {45u, kItemCategoryItem},      {46u, kItemCategoryItem},
    {47u, kItemCategoryItem},      {48u, kItemCategoryItem},      {25u, kItemCategoryItem},
    {26u, kItemCategoryItem},      {31u, kItemCategoryItem},      {7u, kItemCategoryItem},
    {57u, kItemCategoryArmor},     {8u, kItemCategoryArmor},      {39u, kItemCategoryArmor},
    {27u, kItemCategoryWeapon},    {46u, kItemCategoryItem},      {47u, kItemCategoryItem},
    {48u, kItemCategoryItem},      {49u, kItemCategoryItem},      {50u, kItemCategoryItem},
    {51u, kItemCategoryItem},      {52u, kItemCategoryItem},      {27u, kItemCategoryItem},
    {28u, kItemCategoryItem},      {29u, kItemCategoryItem},      {30u, kItemCategoryItem},
    {78u, kItemCategoryWeapon},    {18u, kItemCategoryAccessory}, {19u, kItemCategoryAccessory},
    {15u, kItemCategoryArmor},     {59u, kItemCategoryArmor},     {50u, kItemCategoryItem},
    {51u, kItemCategoryItem},      {52u, kItemCategoryItem},      {53u, kItemCategoryItem},
    {54u, kItemCategoryItem},      {15u, kItemCategoryItem},      {23u, kItemCategoryAccessory},
    {26u, kItemCategoryAccessory}, {8u, kItemCategoryItem},       {27u, kItemCategoryArmor},
    {46u, kItemCategoryArmor},     {64u, kItemCategoryArmor},     {19u, kItemCategoryWeapon},
    {81u, kItemCategoryWeapon},    {48u, kItemCategoryItem},      {49u, kItemCategoryItem},
}};

const std::array<u8, kFairyExploreTripCount> kFairyFortuneLabelCaps{{15u, 20u, 25u}};

const std::array<std::array<u16, 8u>, 2u> kCasinoHighLowMultipliers{{
    {0x0078u, 0x00B4u, 0x0145u, 0x02BCu, 0x0717u, 0x0E10u, 0x1C20u, 0x3840u},
    {0x0064u, 0x006Eu, 0x00F0u, 0x0398u, 0x0B54u, 0x16A8u, 0x54C4u, 0xDAC0u},
}};

FairyVillageSim::FairyVillageSim(const data::PrototypeCatalog* catalog, sim_rules::RuleLimits limits,
                                 sim::RulePipelineRegistry* pipelines, sim::EventBus* event_bus)
    : m_catalog(catalog), m_limits(limits), m_pipelines(pipelines), m_event_bus(event_bus) {
    Reset();
}

void FairyVillageSim::Reset() {
    m_state = FairyVillageState{};
    m_state.fairies.resize(kFairyArchetypeCount);
    for (u32 i = 0u; i < kFairyArchetypeCount; ++i) {
        m_state.fairies[i].archetype_index = i;
        m_state.fairies[i].name = Str{kFairyArchetypes[i].name.data()};
        m_state.fairies[i].stats = kFairyArchetypes[i].stats;
    }
    m_state.rooms.resize(kFairyClassicRoomCount);
}

u32 FairyVillageSim::ActiveFairyCount() const noexcept {
    u32 count = 0u;
    for (const auto& fairy : m_state.fairies) {
        if (fairy.active) ++count;
    }
    return count;
}

u32 FairyVillageSim::MaxPopulation() const noexcept {
    const u32 base = m_limits.IsClassic() ? kFairyClassicMaxPopulation : 256u;
    if (m_pipelines != nullptr) {
        const std::array<std::pair<StrView, f64>, 1u> params{{{"unlocked", m_limits.IsClassic() ? 0.0 : 1.0}}};
        const auto res = bof3::core::EvaluateLuauRule(m_pipelines, "bof3.village_fairy_limit"_id,
                                                      static_cast<f64>(base), "fairy_limit", params);
        if (!res.cancelled && std::isfinite(res.value) && res.value > 0.0) {
            return static_cast<u32>(std::llround(res.value));
        }
    }
    return base;
}

i64 FairyVillageSim::MaxFoodStock() const noexcept {
    const i64 base = m_limits.IsClassic() ? static_cast<i64>(kFairyClassicMaxFood) : 999999;
    if (m_pipelines != nullptr) {
        const std::array<std::pair<StrView, f64>, 1u> params{{{"unlocked", m_limits.IsClassic() ? 0.0 : 1.0}}};
        const auto res = bof3::core::EvaluateLuauRule(m_pipelines, "bof3.village_food_limit"_id, static_cast<f64>(base),
                                                      "food_limit", params);
        if (!res.cancelled && std::isfinite(res.value) && res.value > 0.0) {
            return static_cast<i64>(std::llround(res.value));
        }
    }
    return base;
}

u32 FairyVillageSim::RoomSlotToJobCode(u32 room_index) noexcept {
    // Retail rooms 0..7 map to job codes 1..8; extra modern rooms 8+ map to 12+.
    if (room_index < kFairyClassicRoomCount) return room_index + 1u;
    return kFirstExtraRoomJob + (room_index - kFairyClassicRoomCount);
}

i32 FairyVillageSim::JobCodeToRoomIndex(u8 job_type) const noexcept {
    if (job_type >= 1u && job_type <= kFairyClassicRoomCount) {
        return static_cast<i32>(job_type - 1u);
    }
    if (job_type >= kFirstExtraRoomJob) {
        const u32 room_idx = kFairyClassicRoomCount + static_cast<u32>(job_type - kFirstExtraRoomJob);
        if (room_idx < m_state.rooms.size()) return static_cast<i32>(room_idx);
    }
    return -1;
}

void FairyVillageSim::InitVillage(u32 battle_count, sim_rules::DeterministicRng& rng) {
    Reset();
    m_state.initialized = true;
    m_state.last_battle_count = battle_count;
    RollFortuneLabels(rng);
    constexpr u32 kFounders = 3u;
    constexpr i64 kStartingFood = 10;
    for (u32 i = 0u; i < kFounders; ++i) {
        JoinOneFairy(battle_count, rng);
    }
    m_state.food_stock = kStartingFood;
    m_state.group_timers[0] = 0u;
    m_state.job_progress = 1u;
    m_state.culture = 0u;
    m_state.clear_power = 0u;
    m_state.build_power = 0u;
    std::ranges::fill(std::span{m_state.group_timers}.subspan(1), battle_count);
    PublishVillageEvent("village.initialized"_id, ActiveFairyCount(), m_state.food_stock);
}

void FairyVillageSim::TickVillage(u32 battle_count, sim_rules::DeterministicRng& rng) {
    m_state.last_updates.clear();
    m_state.joined_log.clear();
    m_state.lost_log.clear();
    m_state.last_battle_count = battle_count;

    const u32 active_count = ActiveFairyCount();
    RollFortuneLabels(rng);
    if (active_count == 0u) {
        InitVillage(battle_count, rng);
        return;
    }

    UpdateFoodStock(active_count, battle_count);
    RaiseScholarCulture(battle_count);
    RaiseScholarJobProgress(battle_count);
    RunPopulationUpkeep(active_count, battle_count, rng);
    ResolveExploreTrips(battle_count, rng);
    ResolveCopyJobs(battle_count, rng);
    ProgressMerchantRooms(battle_count);
    ProgressMusicRooms(battle_count);
    SumClearBuildPower();

    PublishVillageEvent("village.tick"_id, ActiveFairyCount(), m_state.food_stock);
}

void FairyVillageSim::RollFortuneLabels(sim_rules::DeterministicRng& rng) {
    constexpr u32 kLabelMask = 0x1Fu;
    constexpr u32 kReductionMask = 0x0Fu;
    constexpr u16 kFirstLabel = 0x9Bu;
    constexpr u16 kReservedLabel = 0x9Fu;
    for (usize row = 0; row < m_state.fortune_messages.size(); ++row) {
        auto& messages = m_state.fortune_messages[row];
        messages.fill(0u);
        const auto cap = kFairyFortuneLabelCaps[row];
        u32 count = 0u;
        u32 tries = 0u;
        while (count < messages.size()) {
            auto value = static_cast<u8>(static_cast<u32>(rng.NextRand()) & kLabelMask);
            if (++tries >= kRollLimit) value = static_cast<u8>(tries % (cap + 1u));
            u32 reductions = 0u;
            while (value > cap) {
                auto dec = static_cast<u32>(rng.NextRand()) & kReductionMask;
                if (++reductions >= kRollLimit) dec = 1u;
                value = static_cast<u8>(value - dec);
            }
            const auto candidate = static_cast<u16>(value + kFirstLabel);
            if (candidate == kReservedLabel || candidate == kReservedLabel + 1u ||
                std::ranges::contains(messages, candidate))
                continue;
            messages[count++] = candidate;
        }
    }
}

void FairyVillageSim::SumClearBuildPower() noexcept {
    u32 clear_sum = 0u;
    u32 build_sum = 0u;
    for (const auto& fairy : m_state.fairies) {
        if (!fairy.active) continue;
        if (fairy.job_type == static_cast<u8>(FairyJobCode::Clear)) {
            clear_sum += fairy.stats[1];
        } else if (fairy.job_type == static_cast<u8>(FairyJobCode::Build)) {
            build_sum += fairy.stats[1];
        }
    }
    m_state.clear_power = !m_limits.IsClassic() ? clear_sum : static_cast<u8>(clear_sum);
    m_state.build_power = !m_limits.IsClassic() ? build_sum : static_cast<u8>(build_sum);
}

void FairyVillageSim::UpdateFoodStock(u32 active_count, u32 battle_count) {
    constexpr u32 kFoodInterval = 5u;
    constexpr i64 kHunterBase = 3;
    const auto dec = static_cast<u16>((battle_count - m_state.group_timers[Food]) / kFoodInterval);
    if (dec == 0u) return;

    i64 hunter_total = 0;
    for (const auto& fairy : m_state.fairies) {
        if (fairy.active && fairy.job_type == static_cast<u8>(FairyJobCode::Hunt)) {
            hunter_total += static_cast<i64>(fairy.stats[0]) + kHunterBase;
        }
    }
    const i64 consumption = static_cast<i64>(!m_limits.IsClassic() ? active_count : static_cast<u8>(active_count)) * 2;
    const i64 net = (hunter_total - consumption) * dec;
    const i64 max_food = MaxFoodStock();
    m_state.food_stock = std::clamp<i64>(m_state.food_stock + net, 0, max_food);
    m_state.group_timers[Food] = battle_count;
}

void FairyVillageSim::RaiseScholarCulture(u32 battle_count) {
    if (m_limits.IsClassic() && m_state.culture >= kFairyClassicMaxCulture) return;

    u32 count = 0u;
    i64 total = 0;
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        if (m_state.rooms[r].type == FairyRoomType::Scholar && m_state.rooms[r].subtype != 0u) {
            const u32 job_code = RoomSlotToJobCode(r);
            for (const auto& fairy : m_state.fairies) {
                if (fairy.active && fairy.job_type == job_code) {
                    ++count;
                    total += fairy.stats.back();
                }
            }
        }
    }
    if (count == 0u) return;

    constexpr u32 kCultureStep = 10u;
    const i64 threshold = (m_state.culture < kFairyCultureThresholdCount)
                              ? static_cast<i64>(kFairyCultureThresholds[m_state.culture])
                              : kFairyCultureThresholds.back() +
                                    static_cast<i64>(m_state.culture - kFairyCultureThresholdCount + 1u) * kCultureStep;
    const u32 wait = static_cast<u32>(std::max<i64>(1, threshold - total));
    if (battle_count - m_state.group_timers[Culture] >= wait) {
        ++m_state.culture;
        m_state.group_timers[Culture] += wait;
        m_state.last_updates.push_back(FairyVillageUpdateNote{CultureUpdate, 0u});
    }
}

void FairyVillageSim::RaiseScholarJobProgress(u32 battle_count) {
    if (m_limits.IsClassic() && m_state.job_progress >= kFairyClassicMaxJobProgress) return;

    u32 count = 0u;
    i64 sum = 0;
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        if (m_state.rooms[r].type == FairyRoomType::Scholar && m_state.rooms[r].subtype == 0u) {
            const u32 job_code = RoomSlotToJobCode(r);
            for (const auto& fairy : m_state.fairies) {
                if (fairy.active && fairy.job_type == job_code) {
                    ++count;
                    sum += fairy.stats.back();
                }
            }
        }
    }
    if (count == 0u) return;

    constexpr i64 kResearchInterval = 20;
    const u32 wait = static_cast<u32>(std::max<i64>(1, kResearchInterval - sum));
    const u32 required_culture = m_state.job_progress < kFairyJobProgressCapCount
                                     ? kFairyJobProgressCaps[m_state.job_progress]
                                     : m_state.job_progress - 2u;
    if (battle_count - m_state.group_timers[Research] >= wait && m_state.culture >= required_culture) {
        ++m_state.job_progress;
        m_state.group_timers[Research] += wait;
        m_state.last_updates.push_back(FairyVillageUpdateNote{ResearchUpdate, 0u});
    }
}

void FairyVillageSim::RunPopulationUpkeep(u32 active_count, u32 battle_count, sim_rules::DeterministicRng& rng) {
    const u32 max_pop = MaxPopulation();
    const u32 row = !m_limits.IsClassic() ? active_count : static_cast<u8>(active_count);

    constexpr u32 kJoinInterval = 10u;
    constexpr u32 kLossInterval = 20u;
    constexpr i64 kFoodPerResident = 4;
    auto& join = m_state.group_timers[Join];
    auto& loss = m_state.group_timers[Loss];
    const i64 surplus = m_state.food_stock - row * kFoodPerResident;
    if (surplus > 0) {
        if (battle_count - loss > kLossInterval) loss = battle_count - kLossInterval;
        if (row >= max_pop) return;
        const i64 slots = surplus / kFoodPerResident + 1;
        const i64 eligible = (battle_count - join) / kJoinInterval;
        const auto count = std::min({slots, eligible, static_cast<i64>(max_pop - row)});
        for (i64 i = 0; i < count; ++i) JoinOneFairy(battle_count, rng);
        if (count) join = battle_count;
        return;
    }
    if (battle_count - join > kJoinInterval) join = battle_count - kJoinInterval;
    if (m_state.food_stock != 0) {
        if (battle_count - loss > kLossInterval) loss = battle_count - kLossInterval;
        return;
    }
    if (row < 2u) return;
    const auto count = std::min((battle_count - loss) / kLossInterval, row - 1u);
    for (u32 i = 0; i < count; ++i) LoseOneFairy(rng);
    if (count) loss = battle_count;
}

void FairyVillageSim::ResolveExploreTrips(u32 battle_count, sim_rules::DeterministicRng& rng) {
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        if (m_state.rooms[r].type != FairyRoomType::Explorer) continue;
        const u8 subtype = std::min<u8>(m_state.rooms[r].subtype, static_cast<u8>(kFairyExploreTripCount - 1u));
        constexpr u32 kTripInterval = 6u;
        constexpr u32 kBaseRisk = 10u;
        constexpr u32 kExpeditionLoss = 0x80u;
        const u32 trip_duration = (static_cast<u32>(subtype) + 1u) * kTripInterval;
        const u32 job_code = RoomSlotToJobCode(r);

        for (u32 idx = 0u; idx < m_state.fairies.size(); ++idx) {
            auto& fairy = m_state.fairies[idx];
            if (!fairy.active || fairy.job_type != job_code) continue;

            if (battle_count - fairy.progress_anchor >= trip_duration) {
                if (fairy.record_state < 2u) {
                    const u32 trip = static_cast<u32>(subtype) * 2u + 1u;
                    const i32 death_chance =
                        static_cast<i32>(trip * kBaseRisk) - static_cast<i32>(fairy.stats[0] * trip);
                    if (std::cmp_greater(death_chance, ExplorerRoll(rng))) {
                        if (ActiveFairyCount() >= 2u) {
                            fairy.active = false;
                            m_state.lost_log.push_back(idx | kExpeditionLoss);
                            continue;
                        }
                        fairy.record_state = kExplorerEmptyHanded;
                    } else {
                        fairy.record_state = ExplorerRoll(rng) < kFairyExploreSuccessRolls[subtype]
                                                 ? kExplorerEmptyHanded
                                                 : kExplorerHasReward;
                    }
                    m_state.last_updates.push_back(FairyVillageUpdateNote{ExplorerUpdate, idx});
                }
            } else {
                fairy.record_state = 1u;
            }
        }
    }
}

FairyVillageSim::ItemPriceFlags FairyVillageSim::LookupItemPriceAndFlags(u8 category, u8 item_index) const noexcept {
    constexpr ItemPriceFlags kMissingPrice{100u, 0u};
    if (m_catalog == nullptr) return kMissingPrice;
    switch (category) {
    case kItemCategoryItem:
        for (const auto& rec : m_catalog->Items().All()) {
            if (rec.active && rec.category_code == 0u && rec.retail_index == item_index) {
                return {static_cast<u32>(std::max<i64>(0, rec.price)), rec.flags};
            }
        }
        break;
    case kItemCategoryWeapon:
        for (const auto& rec : m_catalog->Weapons().All()) {
            if (rec.active && rec.retail_index == item_index) {
                return {static_cast<u32>(std::max<i64>(0, rec.price)), rec.flags};
            }
        }
        break;
    case kItemCategoryArmor:
        for (const auto& rec : m_catalog->Armors().All()) {
            if (rec.active && rec.retail_index == item_index) {
                return {static_cast<u32>(std::max<i64>(0, rec.price)), rec.flags};
            }
        }
        break;
    default:
        for (const auto& rec : m_catalog->Accessories().All()) {
            if (rec.active && rec.retail_index == item_index) {
                return {static_cast<u32>(std::max<i64>(0, rec.price)), rec.flags};
            }
        }
        break;
    }
    return kMissingPrice;
}

void FairyVillageSim::ResolveCopyJobs(u32 battle_count, sim_rules::DeterministicRng& rng) {
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        if (m_state.rooms[r].type != FairyRoomType::Copy) continue;
        const u32 job_code = RoomSlotToJobCode(r);

        for (u32 idx = 0u; idx < m_state.fairies.size(); ++idx) {
            auto& fairy = m_state.fairies[idx];
            if (!fairy.active || fairy.job_type != job_code) continue;
            if ((fairy.copy_slot_state & ~kCopyCategoryMask) != kCopyPending) continue;

            const u8 category = fairy.copy_slot_state & kCopyCategoryMask;
            const auto info = LookupItemPriceAndFlags(category, fairy.record_state);
            u32 class_idx = kFairyCopyClassCount - 1u;
            for (u32 c = 0u; c < kFairyCopyClassCount; ++c) {
                if (static_cast<u16>(info.price) <= kFairyCopyClasses[c].max_price) {
                    class_idx = c;
                    break;
                }
            }
            const u32 wait = kFairyCopyClasses[class_idx].wait_battles;
            if (battle_count - fairy.progress_anchor < wait) continue;

            fairy.copy_slot_state &= kCopyCategoryMask;
            if ((info.flags & kItemFlagUnsellable) != 0u) {
                fairy.copy_slot_state |= kCopyReturned;
            } else {
                constexpr i32 kSkillDivisor = 20;
                constexpr i32 kBaseBreakChance = 30;
                const i32 base = kFairyCopyClasses[class_idx].base_chance;
                const i32 skill = fairy.stats.back();
                const i32 chance = std::clamp<i32>(base + base * skill / kSkillDivisor, 0, kPercent);
                if (chance > CopyRoll(rng)) {
                    fairy.copy_slot_state |= kCopySuccess;
                } else {
                    if (CopyRoll(rng) >= kBaseBreakChance - skill * 2) {
                        fairy.copy_slot_state |= kCopyReturned;
                    } else {
                        fairy.copy_slot_state = kCopyBroken;
                        fairy.record_state = kFairyCopyBrokenItemId;
                    }
                }
            }
            m_state.last_updates.push_back(FairyVillageUpdateNote{CopyUpdate, idx});
        }
    }
}

void FairyVillageSim::ProgressMerchantRooms(u32 battle_count) {
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        auto& room = m_state.rooms[r];
        if (room.type != FairyRoomType::Merchant) continue;
        if (room.level == 0u) {
            room.level = 1u;
            room.timer_anchor = battle_count;
            continue;
        }
        const u32 hard_cap = !m_limits.IsClassic() ? 99u : kFairyClassicMaxMerchantLevel;
        if (room.level >= hard_cap) continue;

        const u32 job_code = RoomSlotToJobCode(r);
        u32 worker_count = 0u;
        u32 weighted_progress = 0u;
        u32 first_worker = static_cast<u32>(m_state.fairies.size());
        for (u32 idx = 0u; idx < m_state.fairies.size(); ++idx) {
            const auto& fairy = m_state.fairies[idx];
            if (fairy.active && fairy.job_type == job_code) {
                if (worker_count == 0u) first_worker = idx;
                ++worker_count;
                weighted_progress += fairy.stats[2];
            }
        }
        if (worker_count == 0u) continue;

        const i32 raw_limit = static_cast<i32>(room.style) * 6 - (static_cast<i32>(weighted_progress) - 12);
        const u32 limit = static_cast<u32>(std::max(5, raw_limit));
        const u32 delta = (battle_count - room.timer_anchor) / limit;
        const u32 culture_cap = std::min(hard_cap, m_state.culture + 4u);
        if (delta != 0u && room.level < culture_cap) {
            room.level = static_cast<u8>(std::min<u32>(culture_cap, static_cast<u32>(room.level) + delta));
            room.timer_anchor = battle_count;
            m_state.last_updates.push_back(FairyVillageUpdateNote{MerchantUpdate, first_worker});
        }
    }
}

void FairyVillageSim::ProgressMusicRooms(u32 battle_count) {
    for (u32 r = 0u; r < m_state.rooms.size(); ++r) {
        auto& room = m_state.rooms[r];
        if (room.type != FairyRoomType::Music) continue;
        if (room.level == 0u) {
            room.level = kInitialMusicLevel;
            room.timer_anchor = battle_count;
            continue;
        }
        const u32 cap = (m_state.culture < kFairyMusicLevelCapCount)
                            ? static_cast<u32>(kFairyMusicLevelCaps[m_state.culture])
                            : (39u + (m_state.culture - 7u) * 4u);
        if (room.level >= cap) continue;

        const u32 job_code = RoomSlotToJobCode(r);
        u32 worker_count = 0u;
        u32 first_worker = static_cast<u32>(m_state.fairies.size());
        for (u32 idx = 0u; idx < m_state.fairies.size(); ++idx) {
            const auto& fairy = m_state.fairies[idx];
            if (fairy.active && fairy.job_type == job_code) {
                if (worker_count == 0u) first_worker = idx;
                ++worker_count;
            }
        }
        if (worker_count == 0u) continue;

        const u32 divisor = (worker_count < 6u) ? (6u - worker_count) : 1u;
        const u32 delta = (battle_count - room.timer_anchor) / divisor;
        if (delta != 0u) {
            room.level = static_cast<u8>(std::min<u32>(cap, static_cast<u32>(room.level) + delta));
            room.timer_anchor = battle_count;
            m_state.last_updates.push_back(FairyVillageUpdateNote{MusicUpdate, first_worker});
        }
    }
}

void FairyVillageSim::JoinOneFairy(u32 battle_count, sim_rules::DeterministicRng& rng) {
    // Expand dynamic slots when UnlockedModern exceeds the 60 retail slots.
    const bool has_free = std::ranges::any_of(m_state.fairies, [](const FairyJobRecord& f) { return !f.active; });
    if (!has_free) {
        if (m_limits.IsClassic()) return;
        const u32 new_slot = static_cast<u32>(m_state.fairies.size());
        const u32 arch = new_slot % kFairyArchetypeCount;
        FairyJobRecord extra{};
        extra.active = true;
        extra.job_type = static_cast<u8>(FairyJobCode::Idle);
        extra.progress_anchor = battle_count;
        extra.archetype_index = arch;
        extra.name = Str{kFairyArchetypes[arch].name.data()};
        extra.stats = kFairyArchetypes[arch].stats;
        m_state.fairies.push_back(std::move(extra));
        m_state.joined_log.push_back(new_slot);
        return;
    }

    u32 index = static_cast<u32>(rng.NextRand()) & kArchetypeMask;
    if (index >= kFairyArchetypeCount) {
        index -= kFairyArchetypeCount;
    }
    const u32 total_slots = static_cast<u32>(m_state.fairies.size());
    for (u32 step = 0u; step < total_slots; ++step) {
        const u32 slot = (index + step) % total_slots;
        auto& fairy = m_state.fairies[slot];
        if (!fairy.active) {
            const u32 arch = slot % kFairyArchetypeCount;
            fairy.active = true;
            fairy.job_type = static_cast<u8>(FairyJobCode::Idle);
            fairy.record_state = 0u;
            fairy.copy_slot_state = 0u;
            fairy.progress_anchor = battle_count;
            fairy.archetype_index = arch;
            fairy.name = Str{kFairyArchetypes[arch].name.data()};
            fairy.stats = kFairyArchetypes[arch].stats;
            m_state.joined_log.push_back(slot);
            return;
        }
    }
}

void FairyVillageSim::LoseOneFairy(sim_rules::DeterministicRng& rng) {
    u32 index = static_cast<u32>(rng.NextRand()) & kArchetypeMask;
    if (index >= kFairyArchetypeCount) {
        index -= kFairyArchetypeCount;
    }
    const u32 total_slots = static_cast<u32>(m_state.fairies.size());
    for (u32 pass = 0u; pass < 2u; ++pass) {
        for (u32 step = 0u; step < total_slots; ++step) {
            const u32 slot = (index + step) % total_slots;
            auto& fairy = m_state.fairies[slot];
            if (fairy.active && (fairy.job_type != static_cast<u8>(FairyJobCode::Hunt) || pass != 0u)) {
                fairy.active = false;
                m_state.lost_log.push_back(slot);
                return;
            }
        }
    }
}

u32 FairyVillageSim::QueryUnlockedMusicTracks(u32 room_index) const noexcept {
    if (room_index >= m_state.rooms.size()) return 0u;
    if (m_state.rooms[room_index].type != FairyRoomType::Music) return 0u;
    return m_state.rooms[room_index].level;
}

u32 FairyVillageSim::QueryAntiqueStockCount(u32 room_index) const noexcept {
    if (room_index >= m_state.rooms.size()) return 0u;
    if (m_state.rooms[room_index].type != FairyRoomType::Antiques) return 0u;
    const u32 job_code = RoomSlotToJobCode(room_index);
    u32 workers = 0u;
    for (const auto& f : m_state.fairies) {
        if (f.active && f.job_type == job_code) ++workers;
    }
    return workers;
}

CasinoHighLowResult FairyVillageSim::RunCasinoHighLow(i64 stake, Span<const u8> guesses, u8 payout_set,
                                                      sim_rules::DeterministicRng& rng) {
    CasinoHighLowResult res{};
    if (stake <= 0 || guesses.empty() || guesses.size() >= kCardCount) {
        return res;
    }
    const i64 capped_stake = !m_limits.IsClassic() ? stake : std::clamp<i64>(stake, 1, 100);
    res.valid = true;
    res.stake = capped_stake;

    // Shuffle 9 unique cards in 1..9 (matching FairyCasino_ShuffleCards).
    res.cards[0] = static_cast<u8>(RollCardValue(kCardCount, rng));
    for (u32 i = 1u; i < kCardCount; ++i) {
        u8 card = 1u;
        for (u32 tries = 0u; tries < kRollLimit; ++tries) {
            card = static_cast<u8>(RollCardValue(kCardCount, rng));
            bool used = false;
            for (u32 j = 0u; j < i; ++j) {
                if (res.cards[j] == card) {
                    used = true;
                    break;
                }
            }
            if (!used) break;
            if (tries + 1u == kRollLimit) {
                for (u8 fallback = 1u; fallback <= kCardCount; ++fallback) {
                    bool seen = false;
                    for (u32 j = 0u; j < i; ++j) {
                        if (res.cards[j] == fallback) seen = true;
                    }
                    if (!seen) {
                        card = fallback;
                        break;
                    }
                }
            }
        }
        res.cards[i] = card;
    }

    // Optional bonus peek mask (matching FairyCasino_HighLowDealCards).
    constexpr u32 kPeekMask = 3u;
    constexpr std::array<u8, 2> kExtraPeekThresholds{8u, 14u};
    if ((static_cast<u32>(rng.NextRand()) & kPeekMask) == 0u) {
        const u32 roll = static_cast<u32>(rng.NextRand()) & kCardMask;
        u8 n = 1u;
        for (auto threshold : kExtraPeekThresholds) {
            if (roll >= threshold) ++n;
        }
        u32 tries = 0u;
        while (n != 0u && tries < kRollLimit) {
            const u8 bit = static_cast<u8>(static_cast<u32>(rng.NextRand()) & (kCardCount - 2u));
            if (((static_cast<u32>(res.bonus_mask) >> bit) & 1u) == 0u) {
                res.bonus_mask |= static_cast<u8>(1u << bit);
                --n;
            }
            ++tries;
        }
    }

    // Reveal guesses (0 = High means card[i-1] < card[i]; 1 = Low means card[i-1] > card[i]).
    bool lost = false;
    for (u32 i = 0u; i < guesses.size(); ++i) {
        const bool next_is_higher = res.cards[i] < res.cards[i + 1u];
        const u8 expected_guess = next_is_higher ? 0u : 1u;
        if (guesses[i] != expected_guess) {
            lost = true;
            break;
        }
        res.streak = static_cast<u8>(i + 1u);
    }

    res.won = !lost && res.streak > 0u;
    if (res.won) {
        const u8 set_idx = (payout_set != 0u) ? 1u : 0u;
        const u16 mult = kCasinoHighLowMultipliers[set_idx][res.streak - 1u];
        res.payout = (capped_stake * static_cast<i64>(mult) + kPercent / 2) / kPercent;
    } else {
        res.payout = 0;
    }

    ++m_state.casino_games_played;
    m_state.casino_net_zenny += (res.payout - capped_stake);
    return res;
}

VillageActionValidation FairyVillageSim::Query(const VillageAction& action) const {
    switch (action.kind) {
    case VillageActionKind::InitVillage:
    case VillageActionKind::TickVillage:
        return {true, {}};

    case VillageActionKind::AssignJob:
        if (action.fairy_slot >= m_state.fairies.size() || !m_state.fairies[action.fairy_slot].active) {
            return {false, "Fairy slot is inactive or out of range."};
        }
        return {true, {}};

    case VillageActionKind::ConfigureRoom:
        if (action.room_index >= m_state.rooms.size()) {
            return {false, "Room index out of range."};
        }
        return {true, {}};

    case VillageActionKind::ExpandVillage:
        if (m_limits.IsClassic() && m_state.rooms.size() >= kFairyClassicRoomCount) {
            return {false, "Classic Fairy Village is capped at 8 rooms."};
        }
        return {true, {}};

    case VillageActionKind::ClaimGift:
        if (action.fairy_slot >= m_state.fairies.size() || !m_state.fairies[action.fairy_slot].active) {
            return {false, "Gift worker slot inactive."};
        }
        return {true, {}};

    case VillageActionKind::ClaimExploreReward:
        if (action.fairy_slot >= m_state.fairies.size() || !m_state.fairies[action.fairy_slot].active) {
            return {false, "Explorer slot inactive."};
        }
        if (m_state.fairies[action.fairy_slot].record_state < 2u) {
            return {false, "Exploration trip is not ready to claim."};
        }
        return {true, {}};

    case VillageActionKind::SubmitCopyJob:
        if (action.fairy_slot >= m_state.fairies.size() || !m_state.fairies[action.fairy_slot].active) {
            return {false, "Copy worker slot inactive."};
        }
        if (action.item_category > kItemCategoryAccessory) {
            return {false, "Invalid item category for copy shop."};
        }
        return {true, {}};

    case VillageActionKind::ClaimCopyResult:
        if (action.fairy_slot >= m_state.fairies.size() || !m_state.fairies[action.fairy_slot].active) {
            return {false, "Copy worker slot inactive."};
        }
        return {true, {}};

    case VillageActionKind::PlayCasinoHighLow:
        if (action.casino_stake <= 0) {
            return {false, "Casino stake must be positive."};
        }
        if (action.casino_guesses.empty() || action.casino_guesses.size() >= kCardCount) {
            return {false, "Casino High/Low requires 1 to 8 guesses."};
        }
        return {true, {}};

    case VillageActionKind::RestAtInn:
        if (action.room_index >= m_state.rooms.size() || m_state.rooms[action.room_index].type != FairyRoomType::Inn) {
            return {false, "Target room is not a Fairy Inn."};
        }
        return {true, {}};
    }
    return {false, "Unknown village action."};
}

VillageActionResult FairyVillageSim::Execute(const VillageAction& action, sim_rules::DeterministicRng& rng) {
    VillageActionResult result{};
    const auto validation = Query(action);
    if (!validation.allowed) {
        result.executed = false;
        result.rejection_reason = validation.reason;
        return result;
    }

    result.executed = true;
    switch (action.kind) {
    case VillageActionKind::InitVillage:
        InitVillage(action.battle_count, rng);
        break;

    case VillageActionKind::TickVillage:
        TickVillage(action.battle_count, rng);
        break;

    case VillageActionKind::AssignJob: {
        auto& fairy = m_state.fairies[action.fairy_slot];
        fairy.job_type = action.job_type;
        fairy.record_state = 0u;
        fairy.copy_slot_state = 0u;
        fairy.progress_anchor = action.battle_count;
        SumClearBuildPower();
        break;
    }

    case VillageActionKind::ConfigureRoom: {
        auto& room = m_state.rooms[action.room_index];
        room.type = action.room_type;
        room.subtype = action.room_subtype;
        room.style = action.room_style;
        room.level = 0u;
        if (room.type == FairyRoomType::Merchant) room.level = 1u;
        if (room.type == FairyRoomType::Music) room.level = kInitialMusicLevel;
        room.timer_anchor = action.battle_count;
        break;
    }

    case VillageActionKind::ExpandVillage: {
        FairyRoomSlot slot{};
        slot.type = action.room_type;
        slot.subtype = action.room_subtype;
        slot.style = action.room_style;
        slot.timer_anchor = action.battle_count;
        m_state.rooms.push_back(slot);
        break;
    }

    case VillageActionKind::ClaimGift: {
        auto& fairy = m_state.fairies[action.fairy_slot];
        const u32 elapsed = action.battle_count - fairy.progress_anchor;
        i32 gift_idx = -1;
        for (u32 i = 0u; i < kFairyGiftCount; ++i) {
            if (elapsed < kFairyGifts[i].battles_required) break;
            gift_idx = static_cast<i32>(i);
        }
        if (gift_idx >= 0 && action.bag_has_space) {
            result.reward_granted = true;
            result.reward_category = kFairyGifts[static_cast<u32>(gift_idx)].item_category;
            result.reward_item_index = kFairyGifts[static_cast<u32>(gift_idx)].item_index;
            result.reward_count = 1u;
            fairy.progress_anchor = action.battle_count;
            PublishVillageEvent("village.gift_claimed"_id, action.fairy_slot, result.reward_item_index);
        }
        break;
    }

    case VillageActionKind::ClaimExploreReward: {
        auto& fairy = m_state.fairies[action.fairy_slot];
        if (fairy.record_state == kExplorerEmptyHanded) {
            fairy.progress_anchor = action.battle_count;
            fairy.record_state = 0u;
        } else if (fairy.record_state == kExplorerHasReward) {
            u32 roll = std::min(static_cast<u32>(rng.NextRand()) & kPercentRollMask, kPercent);
            const i32 room_idx = JobCodeToRoomIndex(fairy.job_type);
            const u8 subtype = (room_idx >= 0 && static_cast<u32>(room_idx) < m_state.rooms.size())
                                   ? std::min<u8>(m_state.rooms[static_cast<u32>(room_idx)].subtype, 2u)
                                   : 0u;
            const auto& rr = kFairyExploreRewardRolls[subtype];
            if (roll < rr.base_roll) {
                roll = 0u;
            } else {
                roll -= rr.base_roll;
            }
            u32 tier = 1u;
            for (; tier < rr.tier_weights.size(); ++tier) {
                if (rr.tier_weights[tier - 1u] >= static_cast<u8>(roll)) break;
                roll -= rr.tier_weights[tier - 1u];
            }
            const u32 offset = (tier - 1u) * 16u + (static_cast<u32>(rng.NextRand()) & 0x0Fu);
            const auto& reward = kFairyExploreRewards[offset];
            if (action.bag_has_space) {
                result.reward_granted = true;
                result.reward_category = reward.item_category;
                result.reward_item_index = reward.item_index;
                result.reward_count = 1u;
                fairy.progress_anchor = action.battle_count;
                fairy.record_state = 0u;
                PublishVillageEvent("village.explore_reward"_id, action.fairy_slot, reward.item_index);
            }
        }
        break;
    }

    case VillageActionKind::SubmitCopyJob: {
        auto& fairy = m_state.fairies[action.fairy_slot];
        fairy.record_state = action.item_index;
        fairy.copy_slot_state = static_cast<u8>(kCopyPending | (action.item_category & kCopyCategoryMask));
        fairy.progress_anchor = action.battle_count;
        break;
    }

    case VillageActionKind::ClaimCopyResult: {
        auto& fairy = m_state.fairies[action.fairy_slot];
        const u8 state_idx =
            std::min<u8>(static_cast<u8>(fairy.copy_slot_state >> 4u), static_cast<u8>(kFairyCopyOutcomeCount - 1u));
        const auto& outcome = kFairyCopyOutcomes[state_idx];
        if (outcome.grant_count == 0u) {
            result.message_id = outcome.message_id;
        } else if (action.bag_has_space) {
            result.reward_granted = true;
            result.reward_category = fairy.copy_slot_state & kCopyCategoryMask;
            result.reward_item_index = fairy.record_state;
            result.reward_count = outcome.grant_count;
            result.message_id = outcome.message_id;
            fairy.record_state = 0u;
            fairy.copy_slot_state = 0u;
            PublishVillageEvent("village.copy_claimed"_id, action.fairy_slot, result.reward_item_index);
        } else {
            result.message_id = outcome.full_message_id;
        }
        break;
    }

    case VillageActionKind::PlayCasinoHighLow:
        result.casino_result = RunCasinoHighLow(
            action.casino_stake, Span<const u8>{action.casino_guesses.data(), action.casino_guesses.size()},
            action.casino_payout_set, rng);
        PublishVillageEvent("village.casino_high_low"_id, result.casino_result.streak, result.casino_result.payout);
        break;

    case VillageActionKind::RestAtInn: {
        const u32 job_code = RoomSlotToJobCode(action.room_index);
        u32 workers = 0u;
        for (const auto& f : m_state.fairies) {
            if (f.active && f.job_type == job_code) ++workers;
        }
        result.inn_hp_percent = kPercent;
        result.inn_ap_percent = (workers > 0u) ? kPercent : kPercent / 2u;
        ++m_state.inn_rest_count;
        PublishVillageEvent("village.inn_rest"_id, action.room_index, result.inn_ap_percent);
        break;
    }
    }

    return result;
}

void FairyVillageSim::PublishVillageEvent(StrID event_id, u32 slot, i64 value) const {
    if (m_event_bus == nullptr) return;
    m_event_bus->Trigger<VillageEvent>(VillageEvent{
        .event_id = event_id,
        .slot = slot,
        .value = value,
    });
}

} // namespace bof3::sim_minigames
