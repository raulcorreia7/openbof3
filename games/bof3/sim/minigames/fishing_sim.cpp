#include <bof3/sim/minigames/fishing_sim.hpp>

#include <algorithm>
#include <cstdlib>

namespace bof3::sim_minigames {

namespace {

using ::core::literals::operator""_id;

constexpr i32 kCoordShift = 16;
constexpr i32 ToCoord(i32 v) noexcept {
    return v << kCoordShift;
}
constexpr i32 kCoordHalf = 0x8000;
constexpr u16 kAreaSeSplash = 1u;
constexpr u16 kAreaSeReelSlow = 2u;
constexpr u16 kAreaSeReelIdle = 3u;
constexpr u16 kAreaSeFail = 4u;
constexpr u16 kAreaSeReelFast = 5u;
constexpr u16 kAreaSeFishJump = 6u;
constexpr u16 kAreaSeTensionWarn = 7u;
constexpr u16 kCatchBgmId = 0x2Au;

struct HeadingDelta {
    i32 dx = 0;
    i32 dy = 0;
};

constexpr std::array<HeadingDelta, 8u> kHeadingOffsets{{
    {-0x0800, -0x0800},
    {0x0000, -0x0C00},
    {0x0800, -0x0800},
    {0x0C00, 0x0000},
    {0x0800, 0x0800},
    {0x0000, 0x0C00},
    {-0x0800, 0x0800},
    {-0x0C00, 0x0000},
}};

} // namespace

// Exact 6 retail rods matching g_FishingRods in area030/04/data.c.
const std::array<FishingRodSpec, kFishingRodCount> kFishingRods{{
    {8u, 0u, 50u, 0u, -1, -2, 3, -3, 15u, 15u},
    {16u, 1u, 65u, 0u, -2, -3, 4, -4, 15u, 15u},
    {2u, 2u, 65u, 1u, -1, -2, 4, -3, 15u, 20u},
    {20u, 0u, 95u, 1u, -2, -3, 5, -5, 10u, 10u},
    {20u, 0u, 65u, 2u, -1, -2, 5, -4, 20u, 20u},
    {20u, 0u, 95u, 2u, -2, -3, 5, -5, 20u, 20u},
}};

// Exact 18 retail lures matching g_FishingLures in area030/04/data.c.
const std::array<FishingLureSpec, kFishingLureCount> kFishingLures{{
    {-ToCoord(1), ToCoord(4), ToCoord(4), 0x001Cu, 0x01u, 0u, 30u, 0u},
    {-ToCoord(2), ToCoord(3), ToCoord(3), 0x02E7u, 0x01u, 1u, 30u, 0u},
    {-ToCoord(3), ToCoord(2), ToCoord(2), 0x02E8u, 0x01u, 2u, 30u, 0u},
    {-ToCoord(4), ToCoord(1), ToCoord(1), 0x02E9u, 0x81u, 3u, 30u, 0u},
    {0, 0, 0, 0x0216u, 0x02u, 0u, 30u, 8u},
    {ToCoord(1), -ToCoord(1), -ToCoord(1), 0x02ECu, 0x02u, 1u, 30u, 8u},
    {ToCoord(2), -ToCoord(2), -ToCoord(2), 0x02EBu, 0x02u, 2u, 30u, 8u},
    {ToCoord(4), -ToCoord(2), -ToCoord(2), 0x02EAu, 0x82u, 3u, 30u, 8u},
    {ToCoord(4), -ToCoord(1), -ToCoord(1), 0x021Au, 0x03u, 0u, 30u, 16u},
    {0, 0, 0, 0x02EDu, 0x03u, 2u, 30u, 16u},
    {ToCoord(4), -ToCoord(1), -ToCoord(1), 0x02EEu, 0x03u, 1u, 30u, 16u},
    {0, 0, 0, 0x02EFu, 0x83u, 3u, 30u, 16u},
    {-ToCoord(2), ToCoord(4), ToCoord(4), 0x0219u, 0x00u, 0u, 30u, 2u},
    {ToCoord(2), -ToCoord(4), -ToCoord(4), 0x02F0u, 0x00u, 1u, 30u, 2u},
    {-ToCoord(4), ToCoord(6), ToCoord(6), 0x02F1u, 0x00u, 2u, 30u, 2u},
    {ToCoord(2), -ToCoord(4), -ToCoord(4), 0x02F2u, 0x80u, 3u, 30u, 2u},
    {-ToCoord(2), ToCoord(1), ToCoord(4), 0x0218u, 0x84u, 3u, 30u, 0u},
    {ToCoord(4), -ToCoord(2), -ToCoord(2), 0x031Cu, 0x85u, 3u, 30u, 0u},
}};

const std::array<u8, 16u> kFishingPullPatterns{{
    0x00u,
    0x04u,
    0x08u,
    0x10u,
    0x04u,
    0x08u,
    0x00u,
    0x10u,
    0x00u,
    0x04u,
    0x10u,
    0x10u,
    0x04u,
    0x00u,
    0x08u,
    0x10u,
}};

// Exact 22 fish species + Manillo (index 22) matching g_FishingSpecies in area030/04/data.c.
const std::array<FishingSpeciesSpec, kFishingSpeciesCount> kFishingSpecies{{
    {0x0204u,
     0x02E6u,
     {0u, 0u, 0u, 0u, 9u, 0u},
     0u,
     3u,
     16u,
     0u,
     30u,
     30u,
     1u,
     0u,
     100u,
     {0x08u, 0x10u, 0x00u, 0x10u, 0x08u, 0x10u, 0x00u, 0x10u, 0x00u, 0x04u, 0x10u, 0x10u, 0x08u, 0x00u, 0x10u, 0x10u}},
    {0x0203u,
     0x001Eu,
     {0u, 0u, 0u, 0u, 9u, 0u},
     0u,
     3u,
     16u,
     0u,
     60u,
     40u,
     0u,
     0u,
     150u,
     {0x04u, 0x04u, 0x10u, 0x10u, 0x00u, 0x04u, 0x10u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x0203u,
     0x0087u,
     {2u, 9u, 9u, 0u, 9u, 0u},
     0u,
     3u,
     12u,
     0u,
     60u,
     50u,
     1u,
     0u,
     200u,
     {0x08u, 0x08u, 0x08u, 0x10u, 0x00u, 0x08u, 0x08u, 0x10u, 0x04u, 0x08u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x0202u,
     0x01B9u,
     {2u, 2u, 9u, 9u, 9u, 0u},
     1u,
     3u,
     12u,
     1u,
     100u,
     70u,
     0u,
     0u,
     250u,
     {0x08u, 0x04u, 0x08u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x10u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x0202u,
     0x024Du,
     {2u, 2u, 9u, 9u, 9u, 0u},
     1u,
     2u,
     12u,
     1u,
     100u,
     70u,
     1u,
     0u,
     300u,
     {0x02u, 0x04u, 0x08u, 0x10u, 0x00u, 0x0Cu, 0x0Cu, 0x10u, 0x00u, 0x0Cu, 0x10u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x001Du,
     0x024Eu,
     {9u, 9u, 2u, 9u, 9u, 0u},
     1u,
     2u,
     8u,
     2u,
     150u,
     80u,
     0u,
     0u,
     400u,
     {0x08u, 0x08u, 0x08u, 0x10u, 0x04u, 0x0Cu, 0x08u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x001Du,
     0x0250u,
     {3u, 3u, 3u, 3u, 9u, 0u},
     1u,
     2u,
     16u,
     1u,
     100u,
     40u,
     1u,
     0u,
     400u,
     {0x00u, 0x0Cu, 0x08u, 0x10u, 0x04u, 0x0Cu, 0x00u, 0x10u, 0x00u, 0x06u, 0x08u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x0303u,
     0x02ACu,
     {9u, 2u, 9u, 9u, 9u, 0u},
     2u,
     2u,
     6u,
     2u,
     150u,
     80u,
     1u,
     0u,
     600u,
     {0x08u, 0x08u, 0x08u, 0x10u, 0x04u, 0x0Cu, 0x08u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x001Du,
     0x0251u,
     {4u, 4u, 4u, 4u, 9u, 0u},
     2u,
     2u,
     12u,
     3u,
     170u,
     90u,
     1u,
     0u,
     700u,
     {0x08u, 0x0Cu, 0x08u, 0x10u, 0x04u, 0x10u, 0x10u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x0Cu, 0x04u, 0x10u, 0x10u}},
    {0x001Du,
     0x02A9u,
     {9u, 9u, 4u, 9u, 9u, 0u},
     3u,
     2u,
     6u,
     3u,
     200u,
     200u,
     1u,
     0u,
     900u,
     {0x00u, 0x04u, 0x08u, 0x10u, 0x04u, 0x08u, 0x00u, 0x10u, 0x00u, 0x04u, 0x10u, 0x10u, 0x04u, 0x00u, 0x08u, 0x10u}},
    {0x0204u,
     0x01BBu,
     {0u, 0u, 0u, 0u, 9u, 0u},
     0u,
     3u,
     16u,
     0u,
     30u,
     30u,
     0u,
     0u,
     100u,
     {0x0Cu, 0x10u, 0x00u, 0x10u, 0x0Cu, 0x10u, 0x00u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u, 0x08u, 0x00u, 0x10u, 0x10u}},
    {0x0203u,
     0x027Bu,
     {9u, 9u, 9u, 0u, 9u, 0u},
     0u,
     3u,
     16u,
     0u,
     50u,
     20u,
     0u,
     0u,
     150u,
     {0x04u, 0x04u, 0x10u, 0x10u, 0x00u, 0x04u, 0x00u, 0x10u, 0x02u, 0x08u, 0x00u, 0x10u, 0x00u, 0x04u, 0x00u, 0x10u}},
    {0x0203u,
     0x007Eu,
     {0u, 0u, 9u, 0u, 9u, 0u},
     0u,
     3u,
     12u,
     0u,
     50u,
     20u,
     0u,
     0u,
     200u,
     {0x04u, 0x04u, 0x04u, 0x10u, 0x00u, 0x08u, 0x08u, 0x10u, 0x00u, 0x08u, 0x08u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x0202u,
     0x027Cu,
     {2u, 3u, 9u, 9u, 9u, 0u},
     1u,
     3u,
     12u,
     1u,
     100u,
     40u,
     1u,
     0u,
     250u,
     {0x08u, 0x08u, 0x08u, 0x10u, 0x04u, 0x0Cu, 0x08u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x001Du,
     0x0252u,
     {2u, 2u, 9u, 2u, 9u, 0u},
     1u,
     2u,
     12u,
     2u,
     150u,
     60u,
     1u,
     0u,
     500u,
     {0x04u, 0x08u, 0x08u, 0x10u, 0x00u, 0x0Cu, 0x10u, 0x10u, 0x00u, 0x0Cu, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x0202u,
     0x027Du,
     {9u, 9u, 3u, 9u, 9u, 0u},
     1u,
     2u,
     8u,
     2u,
     150u,
     60u,
     1u,
     0u,
     400u,
     {0x00u, 0x04u, 0x10u, 0x10u, 0x04u, 0x0Cu, 0x00u, 0x10u, 0x00u, 0x10u, 0x00u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x0303u,
     0x02AAu,
     {9u, 2u, 9u, 9u, 9u, 0u},
     1u,
     2u,
     16u,
     2u,
     150u,
     70u,
     0u,
     0u,
     500u,
     {0x00u, 0x04u, 0x08u, 0x10u, 0x00u, 0x0Cu, 0x0Cu, 0x10u, 0x00u, 0x0Cu, 0x10u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x001Du,
     0x024Fu,
     {3u, 9u, 9u, 9u, 9u, 0u},
     2u,
     2u,
     6u,
     2u,
     150u,
     100u,
     0u,
     0u,
     600u,
     {0x00u, 0x0Cu, 0x10u, 0x10u, 0x04u, 0x0Cu, 0x10u, 0x10u, 0x00u, 0x10u, 0x00u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u}},
    {0x0303u,
     0x02ABu,
     {9u, 3u, 9u, 9u, 9u, 0u},
     2u,
     2u,
     12u,
     3u,
     170u,
     120u,
     0u,
     0u,
     700u,
     {0x08u, 0x0Cu, 0x10u, 0x10u, 0x08u, 0x10u, 0x00u, 0x10u, 0x04u, 0x04u, 0x10u, 0x10u, 0x0Cu, 0x04u, 0x10u, 0x10u}},
    {0x001Du,
     0x027Eu,
     {4u, 9u, 9u, 4u, 9u, 0u},
     3u,
     2u,
     6u,
     3u,
     200u,
     160u,
     1u,
     0u,
     800u,
     {0x04u, 0x08u, 0x08u, 0x10u, 0x00u, 0x0Cu, 0x10u, 0x10u, 0x04u, 0x0Cu, 0x10u, 0x10u, 0x00u, 0x04u, 0x10u, 0x10u}},
    {0x001Du,
     0x02ADu,
     {5u, 5u, 5u, 5u, 9u, 0u},
     3u,
     1u,
     8u,
     4u,
     255u,
     240u,
     0u,
     0u,
     999u,
     {0x08u, 0x04u, 0x08u, 0x10u, 0x00u, 0x08u, 0x10u, 0x10u, 0x04u, 0x10u, 0x10u, 0x10u, 0x04u, 0x00u, 0x10u, 0x10u}},
    {0x0202u,
     0x02D8u,
     {2u, 2u, 2u, 2u, 9u, 0u},
     1u,
     2u,
     8u,
     2u,
     100u,
     70u,
     1u,
     0u,
     300u,
     {0x04u, 0x04u, 0x04u, 0x10u, 0x04u, 0x04u, 0x04u, 0x10u, 0x04u, 0x04u, 0x04u, 0x10u, 0x04u, 0x04u, 0x04u, 0x10u}},
    {0x01BCu,
     0x01BAu,
     {9u, 9u, 9u, 9u, 0u, 9u},
     1u,
     3u,
     16u,
     0u,
     30u,
     200u,
     0u,
     0u,
     500u,
     {0x00u, 0x04u, 0x08u, 0x10u, 0x04u, 0x08u, 0x00u, 0x10u, 0x00u, 0x04u, 0x10u, 0x10u, 0x04u, 0x00u, 0x08u, 0x10u}},
}};

const std::array<u16, kFishingRankCount> kFishingRankThresholds{{
    100u,
    300u,
    500u,
    1000u,
    1500u,
    2000u,
    3000u,
    4000u,
    5000u,
    7000u,
    9000u,
    9500u,
    0xFFFFu,
}};

const std::array<FishingTechPattern, kFishingTechPatternCount> kFishingTechPatterns{{
    {{1u, 0u, 1u, 0x80u, 0u, 0u}, 4u, 1},
    {{1u, 1u, 0x80u, 0u, 0u, 0u}, 3u, 2},
    {{1u, 1u, 0u, 1u, 0x80u, 0u}, 5u, 3},
    {{1u, 1u, 0u, 0u, 1u, 0x81u}, 6u, 4},
}};

const std::array<ManilloTradeRow, kManilloTradeCount> kManilloTrades{{
    {0x03u, 0x02u, {0x03u, 0x02u, 0xFFu}, {0x01u, 0x01u, 0x00u}},
    {0x24u, 0x02u, {0x03u, 0x01u, 0xFFu}, {0x01u, 0x02u, 0x00u}},
    {0x05u, 0x01u, {0x04u, 0x03u, 0xFFu}, {0x02u, 0x02u, 0x00u}},
    {0x09u, 0x02u, {0x06u, 0x0Cu, 0xFFu}, {0x01u, 0x03u, 0x00u}},
    {0x0Bu, 0x02u, {0x0Fu, 0x0Bu, 0xFFu}, {0x01u, 0x04u, 0x00u}},
    {0x14u, 0x00u, {0x07u, 0x10u, 0x0Eu}, {0x01u, 0x02u, 0x03u}},
    {0x04u, 0x03u, {0x11u, 0x0Fu, 0x0Du}, {0x01u, 0x02u, 0x02u}},
    {0x05u, 0x03u, {0x07u, 0x06u, 0x0Eu}, {0x02u, 0x02u, 0x04u}},
    {0x21u, 0x00u, {0x13u, 0x05u, 0x15u}, {0x01u, 0x01u, 0x05u}},
    {0x12u, 0x03u, {0x08u, 0x06u, 0xFFu}, {0x03u, 0x05u, 0x00u}},
    {0x18u, 0x03u, {0x09u, 0x0Eu, 0xFFu}, {0x01u, 0x02u, 0x00u}},
    {0x13u, 0x03u, {0x08u, 0x11u, 0x0Du}, {0x02u, 0x02u, 0x05u}},
    {0x20u, 0x00u, {0x09u, 0x12u, 0x15u}, {0x01u, 0x02u, 0x05u}},
    {0x13u, 0x01u, {0x13u, 0x08u, 0xFFu}, {0x01u, 0x02u, 0x00u}},
    {0x33u, 0x01u, {0x13u, 0x0Eu, 0x0Du}, {0x01u, 0x09u, 0x09u}},
    {0x14u, 0x03u, {0x12u, 0x11u, 0x0Du}, {0x02u, 0x03u, 0x09u}},
    {0x15u, 0x03u, {0x08u, 0x06u, 0x0Eu}, {0x03u, 0x09u, 0x09u}},
    {0x03u, 0x03u, {0x09u, 0x08u, 0x12u}, {0x01u, 0x01u, 0x02u}},
    {0x18u, 0x01u, {0x14u, 0x13u, 0x09u}, {0x01u, 0x03u, 0x01u}},
    {0x1Fu, 0x02u, {0x14u, 0x13u, 0x09u}, {0x01u, 0x01u, 0x03u}},
    {0x16u, 0x03u, {0x14u, 0x09u, 0x05u}, {0x01u, 0x02u, 0x05u}},
    {0x19u, 0x03u, {0x14u, 0x13u, 0x05u}, {0x01u, 0x03u, 0x05u}},
    {0x04u, 0x03u, {0x08u, 0x04u, 0x03u}, {0x01u, 0x05u, 0x05u}},
    {0x05u, 0x03u, {0x11u, 0x04u, 0x03u}, {0x01u, 0x09u, 0x09u}},
    {0x14u, 0x00u, {0x06u, 0x04u, 0x03u}, {0x02u, 0x05u, 0x05u}},
    {0x1Du, 0x03u, {0x01u, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x21u, 0x03u, {0x01u, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x25u, 0x03u, {0x02u, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x29u, 0x03u, {0x02u, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x1Eu, 0x03u, {0x0Du, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x22u, 0x03u, {0x0Du, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x26u, 0x03u, {0x10u, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x2Au, 0x03u, {0x10u, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x1Fu, 0x03u, {0x12u, 0x07u, 0x10u}, {0x01u, 0x01u, 0x02u}},
    {0x23u, 0x03u, {0x12u, 0x07u, 0x10u}, {0x01u, 0x01u, 0x02u}},
    {0x27u, 0x03u, {0x12u, 0x07u, 0x10u}, {0x01u, 0x01u, 0x02u}},
    {0x2Bu, 0x03u, {0x12u, 0x07u, 0x10u}, {0x01u, 0x01u, 0x02u}},
    {0x1Du, 0x03u, {0x0Cu, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x21u, 0x03u, {0x0Cu, 0xFFu, 0xFFu}, {0x03u, 0x00u, 0x00u}},
    {0x25u, 0x03u, {0x0Bu, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x29u, 0x03u, {0x0Bu, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x1Eu, 0x03u, {0x04u, 0x03u, 0xFFu}, {0x02u, 0x03u, 0x00u}},
    {0x22u, 0x03u, {0x04u, 0x03u, 0xFFu}, {0x02u, 0x03u, 0x00u}},
    {0x26u, 0x03u, {0x04u, 0x03u, 0xFFu}, {0x03u, 0x02u, 0x00u}},
    {0x2Au, 0x03u, {0x04u, 0x03u, 0xFFu}, {0x03u, 0x02u, 0x00u}},
    {0x58u, 0x00u, {0x04u, 0x03u, 0xFFu}, {0x01u, 0x01u, 0x00u}},
    {0x58u, 0x00u, {0x10u, 0xFFu, 0xFFu}, {0x02u, 0x00u, 0x00u}},
    {0x58u, 0x00u, {0x0Fu, 0x11u, 0xFFu}, {0x01u, 0x01u, 0x00u}},
    {0x58u, 0x00u, {0x07u, 0x04u, 0x03u}, {0x02u, 0x01u, 0x01u}},
    {0x58u, 0x00u, {0x10u, 0x12u, 0xFFu}, {0x02u, 0x01u, 0x00u}},
    {0x58u, 0x00u, {0x10u, 0x12u, 0xFFu}, {0x02u, 0x01u, 0x00u}},
    {0x58u, 0x00u, {0x13u, 0x12u, 0xFFu}, {0x01u, 0x01u, 0x00u}},
    {0x42u, 0x01u, {0x09u, 0x08u, 0x05u}, {0x01u, 0x02u, 0x01u}},
    {0x28u, 0x02u, {0x09u, 0x08u, 0x06u}, {0x01u, 0x02u, 0x01u}},
    {0x14u, 0x03u, {0x11u, 0x07u, 0x0Du}, {0x03u, 0x03u, 0x05u}},
}};

const std::array<std::array<u8, kManilloShopSlots>, kManilloShopCount> kManilloShopStock{{
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x02u, 0x01u, 0x00u, 0x19u, 0x1Au, 0x1Bu, 0x1Cu, 0x2Du, 0x36u, 0x10u},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x03u, 0x04u, 0x25u, 0x26u, 0x27u, 0x28u, 0x2Eu, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x06u, 0x07u, 0x05u, 0x1Du, 0x1Eu, 0x1Fu, 0x20u, 0x2Fu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x16u, 0x17u, 0x18u, 0x29u, 0x2Au, 0x2Bu, 0x2Cu, 0x30u, 0x34u, 0x35u},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x09u, 0x0Bu, 0x11u, 0x0Au, 0x0Fu, 0x10u, 0x31u, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x0Du, 0x0Eu, 0x21u, 0x22u, 0x23u, 0x24u, 0x32u, 0xFFu, 0xFFu, 0xFFu},
    {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
    {0x12u, 0x13u, 0x14u, 0x15u, 0x08u, 0x33u, 0xFFu, 0xFFu, 0xFFu, 0xFFu},
}};

void InitCastGauge(FishingCastGauge& gauge, const FishingRodSpec& rod) noexcept {
    gauge.pos = 0;
    gauge.step_delta = static_cast<i32>(rod.cast_power_speed);
    gauge.quad_velocity = 0;
}

void StepCastGauge(FishingCastGauge& gauge, const FishingRodSpec& rod) noexcept {
    const i32 speed = gauge.step_delta;
    if (speed == 0) return;

    switch (rod.cast_sweep_direction) {
    case 0u:
        gauge.pos += speed;
        if (gauge.step_delta > 0 && gauge.pos >= 0xFF) {
            gauge.pos = 0xFF;
            gauge.step_delta = -gauge.step_delta;
        } else if (gauge.step_delta < 0 && gauge.pos <= 0) {
            gauge.pos = 0;
            gauge.step_delta = -gauge.step_delta;
        }
        break;
    case 1u:
        if (gauge.pos == 0xFF) {
            gauge.pos = 0;
        } else {
            gauge.pos += speed;
            if (gauge.pos >= 0x100) {
                gauge.pos = 0xFF;
            }
        }
        break;
    case 2u:
        if (gauge.quad_velocity < 0) {
            gauge.quad_velocity += speed;
            if (gauge.quad_velocity >= 0) {
                gauge.quad_velocity = -1;
            }
        } else {
            gauge.quad_velocity += speed;
        }
        gauge.pos += gauge.quad_velocity;
        if (gauge.quad_velocity > 0) {
            if (gauge.pos >= 0xFF) {
                gauge.pos = 0xFF;
                gauge.quad_velocity = -gauge.quad_velocity;
            }
        } else if (gauge.pos <= 0) {
            gauge.pos = 0;
            gauge.quad_velocity = 0;
        }
        break;
    default:
        break;
    }
}

FishingCastResult ComputeCastDistance(const FishingRodSpec& rod, i32 cast_power, i32 player_y_fixed) noexcept {
    FishingCastResult res{};
    const i32 start_y = player_y_fixed - kCoordHalf;
    res.distance = (static_cast<i32>(rod.max_distance) * cast_power) / 255 + 8;
    res.cue_index = std::min(3, res.distance / 15);
    res.target_y = start_y - (res.distance << 15);
    res.camera_target_y = std::clamp(res.target_y, kFishingCameraYMin, kFishingCameraYMax);
    return res;
}

void StepTechRhythm(FishingLureState& lure, const FishingLureSpec& spec, bool pressed) noexcept {
    for (u32 i = 0u; i < kFishingTechPatternCount; ++i) {
        const u8 step = lure.tech_steps[i];
        const u8 expected = kFishingTechPatterns[i].frames[step] & 0x7Fu;
        i32 mode = 0;

        if (step != 0u && lure.tech_timers[i] > 0u) {
            lure.tech_timers[i] = static_cast<u8>(lure.tech_timers[i] - 1u);
        }

        if (pressed) {
            if (step != 0u) {
                if (lure.tech_timers[i] < 4u) {
                    mode = (expected == 1u) ? 1 : 2;
                } else {
                    mode = 2;
                }
            } else {
                mode = 1;
            }
        } else if (lure.tech_timers[i] == 0u) {
            mode = (expected == 0u) ? 1 : 2;
        }

        if (mode == 1) {
            if ((kFishingTechPatterns[i].frames[step] & 0x80u) != 0u) {
                const i8 target_tech =
                    static_cast<i8>(static_cast<i8>(spec.depth_level) + kFishingTechPatterns[i].growth);
                if (target_tech >= lure.tech_level) {
                    lure.tech_level = target_tech;
                    lure.tech_decay_timer = spec.tech_decay_frames;
                }
                lure.tech_steps[i] = 0u;
                lure.tech_timers[i] = 0u;
            } else {
                lure.tech_steps[i] = static_cast<u8>(step + 1u);
                lure.tech_timers[i] = 0x0Cu;
            }
        } else if (mode == 2) {
            lure.tech_steps[i] = 0u;
            lure.tech_timers[i] = 0u;
        }
    }
}

void StepLureFloat(FishingLureState& lure, const FishingLureSpec& spec, i32 vel_x, i32 vel_y,
                   std::vector<FishingAudioCue>* out_cues) {
    if (lure.tech_decay_timer != 0u) {
        lure.tech_decay_timer = static_cast<u8>(lure.tech_decay_timer - 1u);
        if (lure.tech_decay_timer == 0u && static_cast<i8>(spec.depth_level) < lure.tech_level) {
            lure.tech_decay_timer = spec.tech_decay_frames;
            lure.tech_level = static_cast<i8>(lure.tech_level - 1);
        }
    }

    lure.pos_x += vel_x;
    lure.pos_y += vel_y;
    const i32 step = lure.bounce_speed + lure.bounce_accel;
    const i32 total = lure.bounce_fixed + step;
    lure.bounce_speed = step;
    lure.bounce_fixed = total;

    if (total > 0 && lure.bounce_accel == 0) {
        if (lure.bounce_flag == 0u) {
            lure.bounce_fixed = 0;
        } else {
            lure.bounce_speed = 0x40000;
            lure.bounce_accel = -0x8000;
            if (out_cues != nullptr) {
                out_cues->push_back(FishingAudioCue{FishingAudioCueKind::LureSplash, kAreaSeSplash, 0u, 1});
            }
        }
    } else if (lure.bounce_fixed < 0 && lure.bounce_accel != 0) {
        lure.bounce_accel = 0;
        lure.bounce_flag = 0u;
    } else {
        lure.bounce_flag = (lure.bounce_fixed > 0) ? 1u : 0u;
    }
}

i8 ClampFishDepth(i32 depth) noexcept {
    if (depth < -48) return -48;
    if (depth > 48) return 48;
    return static_cast<i8>(depth);
}

u16 ApplyFishStaminaDelta(u16 stamina, u16 stamina_max, i8 delta) noexcept {
    const i32 updated = static_cast<i32>(stamina) + static_cast<i32>(delta);
    if (updated < 0) return 0u;
    if (updated > static_cast<i32>(stamina_max)) return stamina_max;
    return static_cast<u16>(updated);
}

bool RollCursorDistanceSnap(const FishingRodSpec& rod, i8 fish_depth, u8 bound, u8 multiplier,
                            sim_rules::DeterministicRng& rng) noexcept {
    const u32 raw = (static_cast<u32>(rod.reel_cursor_size) * 8u + 0x18u) * static_cast<u32>(multiplier);
    const i32 distance = std::abs(static_cast<i32>(fish_depth) - static_cast<i32>(bound));
    const u32 diff = static_cast<u32>(distance) & 0xFFu;
    const u32 threshold = raw & 0xFFu;

    u32 flag = 0x0Eu;
    if (diff < (threshold >> 2u)) {
        flag = 1u;
    } else if (diff < (threshold >> 1u)) {
        flag = 2u;
    } else if (diff < threshold) {
        flag = 4u;
    } else if (diff < (threshold << 2u)) {
        flag = 8u;
    }

    return (static_cast<u32>(rng.NextRand()) & 0x0Fu) < (flag & 0xFFu);
}

u64 ComputeCatchScore(u8 species_index, u32 length_cm, bool unlocked_modern) noexcept {
    if (species_index >= kFishingSpeciesCount) return 0u;
    const auto& spec = kFishingSpecies[species_index];
    if (spec.catch_limit == 0u) return spec.catch_score;
    if (length_cm >= spec.catch_limit) {
        if (unlocked_modern && length_cm > spec.catch_limit) {
            // Uncapped modern bonus scales linearly above retail catch_limit.
            return (static_cast<u64>(spec.catch_score) * static_cast<u64>(length_cm)) / spec.catch_limit;
        }
        return spec.catch_score;
    }
    const u64 q = (static_cast<u64>(length_cm) * 10u) / static_cast<u64>(spec.catch_limit);
    const u64 score = (static_cast<u64>(spec.catch_score) * q) / 10u;
    return unlocked_modern ? score : (score & 0xFFFFu);
}

u64 ComputeTotalFishingScore(Span<const u32> best_catches, bool unlocked_modern) noexcept {
    u64 total = 0u;
    const u32 limit = static_cast<u32>(std::min<::core::usize>(best_catches.size(), kFishingRecordSlots));
    for (u32 i = 0u; i < limit; ++i) {
        if (best_catches[i] != 0u && i < kFishingSpeciesCount) {
            total += ComputeCatchScore(static_cast<u8>(i), best_catches[i], unlocked_modern);
        }
    }
    return unlocked_modern ? total : (total & 0xFFFFu);
}

u8 ComputeFishingRank(u64 total_score) noexcept {
    for (u8 rank = 0u; rank < kFishingRankCount; ++rank) {
        if (total_score < static_cast<u64>(kFishingRankThresholds[rank])) {
            return rank;
        }
    }
    return static_cast<u8>(kFishingRankCount - 1u);
}

FishingSim::FishingSim(const data::PrototypeCatalog* catalog, sim_rules::RuleLimits limits, sim::EventBus* event_bus)
    : m_catalog(catalog), m_limits(limits), m_event_bus(event_bus) {
    ResetSession(0u, 0u, 1u);
}

void FishingSim::ResetSession(u8 rod_index, u8 lure_index, u8 lure_stock) {
    m_state.phase = FishingPhase::Idle;
    m_state.rod_index = std::min<u8>(rod_index, static_cast<u8>(kFishingRodCount - 1u));
    m_state.lure_index = std::min<u8>(lure_index, static_cast<u8>(kFishingLureCount - 1u));
    m_state.lure_stock = lure_stock;
    m_state.frame_count = 0u;
    InitCastGauge(m_state.cast_gauge, kFishingRods[m_state.rod_index]);
    m_state.lure = FishingLureState{};
    m_state.lure.tech_level = static_cast<i8>(kFishingLures[m_state.lure_index].depth_level);
    m_state.gauge_center = 0;
    m_state.gauge_vel = 0;
    m_state.gauge_auto_timer = 0u;
    m_state.reel_selection = 0;
    m_state.reel_burst_timer = 0u;
    m_state.reel_mode = FishingReelMode::Idle;
    m_state.prev_reel_mode = FishingReelMode::Idle;
    m_state.hooked_fish_index = -1;
    SyncCatalogMetadata();
}

void FishingSim::SyncCatalogMetadata() {
    m_state.equipped_rod_name.clear();
    m_state.equipped_lure_name.clear();
    if (m_catalog == nullptr) return;
    const u32 rod_acc_id = static_cast<u32>(kFirstRodAccessoryId) + m_state.rod_index;
    const u32 lure_acc_id = static_cast<u32>(kFirstLureAccessoryId) + m_state.lure_index;
    for (const auto& acc : m_catalog->Accessories().All()) {
        if (!acc.active) continue;
        if (acc.retail_index == rod_acc_id) {
            m_state.equipped_rod_name = acc.name;
        } else if (acc.retail_index == lure_acc_id) {
            m_state.equipped_lure_name = acc.name;
        }
    }
}

void FishingSim::SpawnPondFish(u8 species_index, u8 fish_row, i32 pos_x, i32 pos_y, i32 depth_z, u16 length_cm) {
    if (species_index >= kFishingSpeciesCount) return;
    const auto& spec = kFishingSpecies[species_index];
    FishingFishState fish{};
    fish.active = true;
    fish.species_index = species_index;
    fish.fish_row = fish_row;
    fish.pos_x = pos_x;
    fish.pos_y = pos_y;
    fish.depth_z = depth_z;
    fish.length_cm = length_cm;
    const u32 max_stamina = std::max<u32>(1u, static_cast<u32>(spec.stamina_scale));
    fish.stamina_max = static_cast<u16>(std::min<u32>(max_stamina, 0xFFFFu));
    fish.stamina = fish.stamina_max;
    m_state.pond_fish.push_back(fish);
}

void FishingSim::ForceHookFish(u32 fish_slot, i32 start_y) {
    if (fish_slot >= m_state.pond_fish.size() || !m_state.pond_fish[fish_slot].active) return;
    m_state.hooked_fish_index = static_cast<i32>(fish_slot);
    m_state.phase = FishingPhase::Hooked;
    auto& fish = m_state.pond_fish[fish_slot];
    fish.pos_y = start_y;
    fish.fight_depth = 0;
    fish.tension_frames = 0u;
    fish.ai_timer = 0u;
    fish.fight_mode = 0u;
    fish.vel_x = 0;
    fish.pull_vel = 0;
    m_state.lure.pos_x = fish.pos_x;
    m_state.lure.pos_y = fish.pos_y;
    m_state.gauge_center = 0;
    m_state.gauge_vel = 0;
    m_state.reel_selection = 0;
}

FishingActionValidation FishingSim::Query(const FishingAction& action) const {
    switch (action.kind) {
    case FishingActionKind::EquipGear:
        if (action.rod_index >= kFishingRodCount) {
            return {false, "Rod index out of range."};
        }
        if (action.lure_index >= kFishingLureCount) {
            return {false, "Lure index out of range."};
        }
        if (m_state.phase == FishingPhase::Hooked || m_state.phase == FishingPhase::LureFlight) {
            return {false, "Cannot change gear while casting or fighting a fish."};
        }
        return {true, {}};

    case FishingActionKind::StartCast:
        if (m_state.phase != FishingPhase::Idle && m_state.phase != FishingPhase::Landed &&
            m_state.phase != FishingPhase::Escaped && m_state.phase != FishingPhase::LineBroke) {
            return {false, "A cast is already active."};
        }
        if (m_state.lure_stock == 0u) {
            return {false, "No lures remaining."};
        }
        return {true, {}};

    case FishingActionKind::LockCastPower:
        if (m_state.phase != FishingPhase::CastSweep) {
            return {false, "Cast gauge is not sweeping."};
        }
        return {true, {}};

    case FishingActionKind::TickFrame:
        if (m_state.phase == FishingPhase::Idle) {
            return {false, "Fishing session is idle."};
        }
        return {true, {}};

    case FishingActionKind::TradeWithManillo: {
        if (action.trade_index >= kManilloTradeCount) {
            return {false, "Manillo trade index out of range."};
        }
        const auto& trade = kManilloTrades[action.trade_index];
        for (u32 slot = 0u; slot < 3u; ++slot) {
            const u8 sp = trade.fish_species[slot];
            const u8 req = trade.fish_counts[slot];
            if (sp == 0xFFu || req == 0u) continue;
            if (sp >= kFishingSpeciesCount || m_state.caught_bag[sp] < req) {
                return {false, "Insufficient caught fish for Manillo trade."};
            }
        }
        return {true, {}};
    }

    case FishingActionKind::ResetSession:
        if (action.rod_index >= kFishingRodCount || action.lure_index >= kFishingLureCount) {
            return {false, "Invalid rod or lure index."};
        }
        return {true, {}};
    }
    return {false, "Unknown fishing action."};
}

FishingStepResult FishingSim::Execute(const FishingAction& action, sim_rules::DeterministicRng& rng) {
    FishingStepResult result{};
    const auto validation = Query(action);
    if (!validation.allowed) {
        result.executed = false;
        result.phase = m_state.phase;
        result.rejection_reason = validation.reason;
        return result;
    }

    result.executed = true;
    const auto& rod = kFishingRods[m_state.rod_index];
    const auto& lure_spec = kFishingLures[m_state.lure_index];

    switch (action.kind) {
    case FishingActionKind::EquipGear:
        m_state.rod_index = action.rod_index;
        m_state.lure_index = action.lure_index;
        m_state.lure_stock = action.lure_stock;
        m_state.lure.tech_level = static_cast<i8>(kFishingLures[m_state.lure_index].depth_level);
        SyncCatalogMetadata();
        break;

    case FishingActionKind::ResetSession:
        ResetSession(action.rod_index, action.lure_index, action.lure_stock);
        break;

    case FishingActionKind::StartCast:
        m_state.phase = FishingPhase::CastSweep;
        InitCastGauge(m_state.cast_gauge, rod);
        m_state.hooked_fish_index = -1;
        m_state.last_catch_new_record = false;
        break;

    case FishingActionKind::LockCastPower: {
        const auto cast = ComputeCastDistance(rod, m_state.cast_gauge.pos);
        m_state.lure.pos_x = ToCoord(15);
        m_state.lure.pos_y = ToCoord(65) - kCoordHalf;
        m_state.lure.target_y = cast.target_y;
        m_state.lure.cue_index = cast.cue_index;
        m_state.lure.bounce_fixed = ToCoord(1);
        m_state.lure.bounce_speed = 0;
        m_state.lure.bounce_accel = 0;
        m_state.lure.tech_level = static_cast<i8>(lure_spec.depth_level);
        m_state.lure.tech_decay_timer = 0u;
        m_state.lure.tech_steps.fill(0u);
        m_state.lure.tech_timers.fill(0u);
        m_state.phase = FishingPhase::LureFlight;
        result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::CastWhoosh, 0u, 0u, cast.distance});
        PublishFishingEvent("fishing.cast"_id, m_state.lure_index, static_cast<u32>(cast.distance));
        break;
    }

    case FishingActionKind::TradeWithManillo: {
        const auto& trade = kManilloTrades[action.trade_index];
        for (u32 slot = 0u; slot < 3u; ++slot) {
            const u8 sp = trade.fish_species[slot];
            const u8 req = trade.fish_counts[slot];
            if (sp == 0xFFu || req == 0u) continue;
            m_state.caught_bag[sp] -= req;
        }
        result.traded_reward_category = trade.reward_category;
        result.traded_reward_item = trade.reward_item_index;
        PublishFishingEvent("fishing.manillo_trade"_id, trade.reward_item_index, trade.reward_category);
        break;
    }

    case FishingActionKind::TickFrame:
        ++m_state.frame_count;
        if (m_state.phase == FishingPhase::CastSweep) {
            StepCastGauge(m_state.cast_gauge, rod);
            if (action.input.lock_cast) {
                FishingAction lock_act{};
                lock_act.kind = FishingActionKind::LockCastPower;
                return Execute(lock_act, rng);
            }
        } else if (m_state.phase == FishingPhase::LureFlight) {
            if (m_state.lure.pos_y <= m_state.lure.target_y) {
                m_state.lure.pos_y = m_state.lure.target_y;
                m_state.lure.bounce_fixed = 0;
                m_state.phase = FishingPhase::Floating;
                result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::LureSplash, kAreaSeSplash, 0u, 1});
            } else {
                m_state.lure.pos_y = std::max(m_state.lure.target_y, m_state.lure.pos_y - 0x4000);
            }
        } else if (m_state.phase == FishingPhase::Floating) {
            StepTechRhythm(m_state.lure, lure_spec, action.input.press_tech);
            i32 vel_x = 0;
            i32 vel_y = 0;
            if (action.input.hold_reel) {
                vel_y = 0x2000;
                m_state.lure.bounce_speed = lure_spec.reel_vz >> 4;
                m_state.reel_mode = FishingReelMode::Slow;
            } else if (action.input.hold_left_or_down) {
                vel_x = -0x2000;
                m_state.lure.bounce_speed = lure_spec.sideways_vz >> 4;
                m_state.reel_mode = FishingReelMode::Fast;
            } else if (action.input.hold_up_or_right) {
                vel_x = 0x2000;
                m_state.lure.bounce_speed = lure_spec.sideways_vz >> 4;
                m_state.reel_mode = FishingReelMode::Fast;
            } else {
                m_state.lure.bounce_speed = lure_spec.idle_vz >> 4;
                m_state.reel_mode = FishingReelMode::Idle;
            }
            StepLureFloat(m_state.lure, lure_spec, vel_x, vel_y, &result.audio_cues);
            EmitReelAudioCue(result.audio_cues);
            StepFloatingFish(rng, result);
            if (m_state.phase == FishingPhase::Floating && m_state.lure.pos_y >= kFishingCatchHeight) {
                m_state.phase = FishingPhase::Idle;
                ++m_state.sessions_completed;
            }
        } else if (m_state.phase == FishingPhase::Hooked) {
            StepReelControls(action.input, result.audio_cues);
            if (m_state.phase == FishingPhase::Landed) {
                result.landed_now = true;
                result.new_record = m_state.last_catch_new_record;
            } else {
                StepReelGauge(result.audio_cues);
                StepHookedFish(rng, result);
            }
        }
        break;
    }

    result.phase = m_state.phase;
    return result;
}

void FishingSim::EmitReelAudioCue(std::vector<FishingAudioCue>& cues) {
    if (m_state.reel_mode == m_state.prev_reel_mode) return;
    switch (m_state.reel_mode) {
    case FishingReelMode::Idle:
        cues.push_back(FishingAudioCue{FishingAudioCueKind::ReelIdle, kAreaSeReelIdle, 0u, 0});
        break;
    case FishingReelMode::Slow:
        cues.push_back(FishingAudioCue{FishingAudioCueKind::ReelSlow, kAreaSeReelSlow, 0u, 1});
        break;
    case FishingReelMode::Fast:
        cues.push_back(FishingAudioCue{FishingAudioCueKind::ReelFast, kAreaSeReelFast, 0u, 2});
        break;
    }
    m_state.prev_reel_mode = m_state.reel_mode;
}

void FishingSim::StepReelControls(const FishingInput& input, std::vector<FishingAudioCue>& cues) {
    const auto& rod = kFishingRods[m_state.rod_index];
    if (m_state.hooked_fish_index < 0 || static_cast<u32>(m_state.hooked_fish_index) >= m_state.pond_fish.size()) {
        return;
    }
    auto& fish = m_state.pond_fish[static_cast<u32>(m_state.hooked_fish_index)];
    m_state.lure.pos_x = fish.pos_x;
    m_state.lure.pos_y = fish.pos_y;

    if (m_state.lure.pos_y >= kFishingCatchHeight) {
        m_state.phase = FishingPhase::Landed;
        fish.active = false;
        const u8 sp = fish.species_index;
        m_state.last_caught_species = sp;
        m_state.last_caught_length = fish.length_cm;
        m_state.last_catch_points = ComputeCatchScore(sp, fish.length_cm, !m_limits.IsClassic());
        m_state.last_catch_new_record = false;
        if (sp < kFishingRecordSlots && m_state.best_catches[sp] < fish.length_cm) {
            m_state.best_catches[sp] = fish.length_cm;
            m_state.last_catch_new_record = true;
        }
        if (sp < kFishingSpeciesCount) {
            ++m_state.caught_bag[sp];
        }
        ++m_state.total_catches;
        ++m_state.sessions_completed;
        cues.push_back(FishingAudioCue{FishingAudioCueKind::CatchLanded, kAreaSeReelIdle, kCatchBgmId,
                                       static_cast<i32>(fish.length_cm)});
        if (m_state.last_catch_new_record) {
            cues.push_back(FishingAudioCue{FishingAudioCueKind::NewRecordFanfare, 2u, kCatchBgmId,
                                           static_cast<i32>(fish.length_cm)});
        }
        PublishFishingEvent("fishing.catch"_id, sp, fish.length_cm);
        return;
    }

    if (input.hold_left_or_down) {
        if (input.press_left_or_down) {
            m_state.reel_mode = FishingReelMode::Fast;
            m_state.reel_burst_timer = 8u;
            m_state.reel_selection = rod.cursor_left_speed;
        } else if (m_state.reel_burst_timer != 0u) {
            --m_state.reel_burst_timer;
        } else {
            m_state.reel_selection = 0;
            m_state.reel_mode = FishingReelMode::Idle;
        }
        if (input.press_reel) {
            fish.reel_nudge = static_cast<i8>(fish.reel_nudge - static_cast<i8>(rod.reel_cursor_size + 2u));
            m_state.reel_mode = (m_state.reel_burst_timer != 0u) ? FishingReelMode::Fast : FishingReelMode::Slow;
            m_state.reel_selection =
                (m_state.reel_burst_timer != 0u) ? rod.cursor_fast_return_speed : rod.cursor_return_speed;
        } else if (input.hold_reel) {
            const u32 mask = 3u >> (rod.reel_cursor_size & 3u);
            fish.reel_nudge = ((m_state.frame_count & mask) == 0u) ? -1 : 0;
            m_state.reel_mode = (m_state.reel_burst_timer != 0u) ? FishingReelMode::Fast : FishingReelMode::Slow;
            m_state.reel_selection =
                (m_state.reel_burst_timer != 0u) ? rod.cursor_fast_return_speed : rod.cursor_return_speed;
        }
    } else if (input.hold_up_or_right) {
        m_state.reel_mode = FishingReelMode::Idle;
        m_state.reel_selection = rod.cursor_right_speed;
        fish.reel_nudge = 0;
    } else if (input.hold_reel) {
        if (input.press_reel) {
            fish.reel_nudge = static_cast<i8>(fish.reel_nudge - static_cast<i8>(rod.reel_cursor_size + 2u));
        } else {
            const u32 mask = 3u >> (rod.reel_cursor_size & 3u);
            fish.reel_nudge = ((m_state.frame_count & mask) == 0u) ? -1 : 0;
        }
        m_state.reel_mode = FishingReelMode::Slow;
        m_state.reel_selection = rod.cursor_return_speed;
    } else {
        m_state.reel_mode = FishingReelMode::Idle;
        m_state.reel_selection = 0;
        fish.reel_nudge = 0;
    }

    EmitReelAudioCue(cues);
}

void FishingSim::StepReelGauge(std::vector<FishingAudioCue>& cues) {
    if (m_state.hooked_fish_index < 0 || static_cast<u32>(m_state.hooked_fish_index) >= m_state.pond_fish.size()) {
        return;
    }
    const auto& rod = kFishingRods[m_state.rod_index];
    const auto& fish = m_state.pond_fish[static_cast<u32>(m_state.hooked_fish_index)];
    const i32 span = static_cast<i32>(rod.reel_cursor_size) * 4;
    const i32 lower = static_cast<i32>(m_state.gauge_center) - span - 12;
    const i32 upper = static_cast<i32>(m_state.gauge_center) + span + 12;

    if (m_state.reel_selection == 0) {
        if (fish.fight_depth > upper || fish.fight_depth < lower) {
            if (m_state.gauge_auto_timer >= 15u) {
                m_state.gauge_vel = (fish.fight_depth < m_state.gauge_center) ? -1 : 1;
            } else {
                ++m_state.gauge_auto_timer;
            }
        } else {
            m_state.gauge_auto_timer = 0u;
            m_state.gauge_vel = 0;
        }
    } else {
        m_state.gauge_auto_timer = 0u;
        m_state.gauge_vel = static_cast<i16>(m_state.reel_selection);
    }

    m_state.gauge_center = static_cast<i16>(m_state.gauge_center + m_state.gauge_vel);
    const i16 min_bound = static_cast<i16>(span - 36);
    const i16 max_bound = static_cast<i16>(36 - span);
    m_state.gauge_center = std::clamp(m_state.gauge_center, min_bound, max_bound);

    if (fish.fight_mode != 3u && (fish.fight_depth > upper || fish.fight_depth < lower) &&
        (m_state.frame_count & 0x0Fu) == 0u) {
        cues.push_back(FishingAudioCue{FishingAudioCueKind::TensionWarning, kAreaSeTensionWarn, 0u,
                                       static_cast<i32>(fish.tension_frames)});
    }
}

void FishingSim::StepFloatingFish(sim_rules::DeterministicRng& rng, FishingStepResult& result) {
    const auto& lure_spec = kFishingLures[m_state.lure_index];
    const u8 lure_kind = lure_spec.type_flags & kLureTypeMask;
    const bool always_chase = (lure_spec.type_flags & kLureAlwaysChaseFlag) != 0u;

    for (u32 idx = 0u; idx < m_state.pond_fish.size(); ++idx) {
        auto& fish = m_state.pond_fish[idx];
        if (!fish.active || fish.species_index >= kFishingSpeciesCount) continue;
        const auto& spec = kFishingSpecies[fish.species_index];
        const i32 dx = m_state.lure.pos_x - fish.pos_x;
        const i32 dy = m_state.lure.pos_y - fish.pos_y;
        const bool in_range = std::abs(dx) <= ToCoord(12) && std::abs(dy) <= ToCoord(12);

        if (fish.ai_timer == 0u) {
            if (in_range) {
                if (dx < 0 && dy < 0)
                    fish.heading = 0u;
                else if (dx == 0 && dy < 0)
                    fish.heading = 1u;
                else if (dx > 0 && dy < 0)
                    fish.heading = 2u;
                else if (dx > 0 && dy == 0)
                    fish.heading = 3u;
                else if (dx > 0 && dy > 0)
                    fish.heading = 4u;
                else if (dx == 0 && dy > 0)
                    fish.heading = 5u;
                else if (dx < 0 && dy > 0)
                    fish.heading = 6u;
                else if (dx < 0 && dy == 0)
                    fish.heading = 7u;

                const i32 pref = (lure_kind < 6u) ? static_cast<i32>(spec.lure_prefs[lure_kind]) : 9;
                const i32 affinity = std::clamp(static_cast<i32>(m_state.lure.tech_level) - pref, -1, 3);
                const u32 roll = static_cast<u32>(rng.NextRand());
                if (affinity == -1) {
                    fish.heading ^= 4u;
                } else if (affinity == 0 && (roll & 0xE0u) != 0u) {
                    fish.heading =
                        static_cast<u8>((fish.heading + ((roll & 0x08u) != 0u ? (roll & 3u) : -(roll & 3u))) & 7u);
                }

                const bool close_enough = std::abs(dx) <= ToCoord(2) && std::abs(dy) <= ToCoord(2);
                const bool bite_roll =
                    (static_cast<u32>(spec.bite_chance) > (static_cast<u32>(rng.NextRand()) & 0x0Fu)) || always_chase;
                if (close_enough && bite_roll && pref != 9) {
                    m_state.hooked_fish_index = static_cast<i32>(idx);
                    m_state.phase = FishingPhase::Hooked;
                    fish.vel_x = 0;
                    fish.vel_y = 0;
                    fish.pull_vel = 0;
                    fish.ai_timer = 0u;
                    fish.fight_depth = 0;
                    fish.tension_frames = 0u;
                    fish.heading = 1u;
                    m_state.lure.pos_x = fish.pos_x;
                    m_state.lure.pos_y = fish.pos_y;
                    result.hooked_now = true;
                    result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::BiteHooked, kAreaSeSplash, 0u,
                                                                static_cast<i32>(fish.species_index)});
                    PublishFishingEvent("fishing.hooked"_id, fish.species_index, fish.length_cm);
                    return;
                }
                fish.ai_timer = (affinity == 3 && (static_cast<u32>(rng.NextRand()) & 3u) == 0u) ? 8u : 16u;
            } else {
                fish.heading = static_cast<u8>(static_cast<u32>(rng.NextRand()) & 7u);
                fish.ai_timer = 16u;
            }
            fish.vel_x = kHeadingOffsets[fish.heading].dx;
            fish.vel_y = kHeadingOffsets[fish.heading].dy;
        } else {
            --fish.ai_timer;
            fish.pos_x = std::clamp(fish.pos_x + fish.vel_x, ToCoord(8), 0x13FFFF);
            fish.pos_y = std::clamp(fish.pos_y + fish.vel_y, ToCoord(17), ToCoord(62));
        }
    }
}

void FishingSim::StepHookedFish(sim_rules::DeterministicRng& rng, FishingStepResult& result) {
    if (m_state.hooked_fish_index < 0 || static_cast<u32>(m_state.hooked_fish_index) >= m_state.pond_fish.size()) {
        return;
    }
    const auto& rod = kFishingRods[m_state.rod_index];
    auto& fish = m_state.pond_fish[static_cast<u32>(m_state.hooked_fish_index)];
    const auto& spec = kFishingSpecies[fish.species_index];

    const i32 span = static_cast<i32>(rod.reel_cursor_size) * 4;
    const u8 center = static_cast<u8>(m_state.gauge_center);
    const u8 lower = static_cast<u8>(center - span - 12);
    const u8 upper = static_cast<u8>(center + span + 12);

    if (fish.pos_y <= kFishingLineBreakY) {
        m_state.phase = FishingPhase::LineBroke;
        if (m_state.lure_stock > 0u) --m_state.lure_stock;
        ++m_state.sessions_completed;
        result.line_broke = true;
        result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::LineBroke, kAreaSeFail, 0u, 1});
        PublishFishingEvent("fishing.line_broke"_id, fish.species_index, 0u);
        return;
    }

    if (fish.fight_mode == 3u) {
        if (fish.jump_frames >= 0x15u) {
            fish.fight_depth = ClampFishDepth(static_cast<i32>(fish.fight_depth) + fish.pull_vel);
        }
        ++fish.jump_frames;
        if (fish.jump_frames >= 28u) {
            fish.fight_mode = 0u;
            fish.jump_frames = 0u;
            fish.pull_vel = 0;
            fish.depth_z = -0x20;
        }
        return;
    }

    // Tension check against upper/lower reel window bounds (exact area030/04 Fishing_FishFight).
    if (static_cast<i8>(upper) < fish.fight_depth) {
        ++fish.tension_frames;
        if (fish.tension_frames >= rod.snap_left_tension) {
            fish.tension_frames = 0u;
            if (m_state.reel_selection < 0 && fish.pull_vel > 0 &&
                RollCursorDistanceSnap(rod, fish.fight_depth, upper, 1u, rng)) {
                m_state.phase = FishingPhase::LineBroke;
                if (m_state.lure_stock > 0u) --m_state.lure_stock;
                ++m_state.sessions_completed;
                result.line_broke = true;
                result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::LineBroke, kAreaSeFail, 0u, 2});
                PublishFishingEvent("fishing.line_broke"_id, fish.species_index, 1u);
                return;
            }
        }
    } else if (fish.fight_depth < static_cast<i8>(lower)) {
        ++fish.tension_frames;
        if (fish.tension_frames >= rod.snap_right_tension) {
            fish.tension_frames = 0u;
            if (RollCursorDistanceSnap(rod, fish.fight_depth, lower, 2u, rng)) {
                m_state.phase = FishingPhase::Escaped;
                ++m_state.sessions_completed;
                result.escaped = true;
                result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::FishEscaped, kAreaSeFail, 0u, 0});
                PublishFishingEvent("fishing.escaped"_id, fish.species_index, 0u);
                return;
            }
        }
    } else {
        fish.tension_frames = 0u;
    }

    // Stamina tier & AI jerk roll (exact Fishing_FishFight).
    if (fish.ai_timer == 0u) {
        const u32 q1 = static_cast<u32>(fish.stamina_max) >> 2u;
        const u32 q2 = static_cast<u32>(fish.stamina_max) >> 1u;
        const u32 q3 = q1 * 3u;
        u8 grade = 0u;
        if (fish.stamina < q1)
            grade = 3u;
        else if (fish.stamina < q2)
            grade = 2u;
        else if (fish.stamina < q3)
            grade = 1u;

        const u32 base = static_cast<u32>(grade) << 2u;
        if ((static_cast<u32>(rng.NextRand()) & 0x0Fu) < spec.pull_odds[base] && fish.depth_z >= -0x3F &&
            fish.fight_depth > 0) {
            fish.depth_z = 0;
            fish.pull_vel = -3;
            fish.stamina = ApplyFishStaminaDelta(fish.stamina, fish.stamina_max, -5);
            fish.fight_mode = 3u;
            fish.jump_frames = 0u;
            result.audio_cues.push_back(FishingAudioCue{FishingAudioCueKind::FishJumpSplash, kAreaSeFishJump, 0u, 1});
            return;
        }

        if ((static_cast<u32>(rng.NextRand()) & 0x0Fu) < spec.pull_odds[base + 1u]) {
            const u32 min_stamina = static_cast<u32>(fish.stamina_max) >> 4u;
            if (fish.stamina > min_stamina) {
                i32 pull = static_cast<i32>(static_cast<u32>(rng.NextRand()) & (spec.size_grade & 0x07u)) + 1;
                if (fish.fight_depth < 0) {
                    pull += static_cast<i32>(static_cast<u32>(rng.NextRand()) & 1u);
                }
                fish.pull_vel = std::clamp(pull, 0, 5);
                if (m_state.reel_selection < 0) {
                    const i32 gap = static_cast<i32>(fish.fight_depth) - static_cast<i32>(m_state.gauge_center);
                    if (gap < -0x30)
                        fish.stamina_delta = -3;
                    else if (gap < -0x18)
                        fish.stamina_delta = -2;
                    else
                        fish.stamina_delta = -1;
                }
            } else {
                fish.pull_vel = 0;
                fish.stamina_delta = 0;
            }
            if (spec.side_pull_flag != 0u && (static_cast<u32>(rng.NextRand()) & 1u) != 0u) {
                fish.vel_x = ((static_cast<u32>(rng.NextRand()) & 1u) != 0u) ? 0x1000 : -0x1000;
            } else {
                fish.vel_x = 0;
            }
            fish.heading = 1u;
            fish.fight_mode = 0u;
        } else if ((static_cast<u32>(rng.NextRand()) & 0x0Fu) < spec.pull_odds[base + 2u]) {
            fish.vel_x = 0;
            fish.pull_vel = 0;
            fish.stamina_delta = 1;
            fish.fight_mode = 1u;
        } else if (fish.fight_depth != 0) {
            fish.stamina_delta = 0;
            fish.pull_vel = -1;
            fish.vel_x = 0;
            fish.fight_mode = 2u;
        }
        fish.ai_timer = static_cast<u8>((8u - grade) * ((static_cast<u32>(rng.NextRand()) & 3u) + 1u));
    } else {
        --fish.ai_timer;
        if (fish.stamina_delta > 0) {
            if ((m_state.frame_count & 0x0Fu) == 0u && fish.pull_vel >= 0 &&
                fish.stamina < (static_cast<u32>(fish.stamina_max) >> 1u)) {
                fish.stamina = ApplyFishStaminaDelta(fish.stamina, fish.stamina_max, fish.stamina_delta);
            }
        } else if ((m_state.frame_count & 1u) != 0u) {
            fish.stamina = ApplyFishStaminaDelta(fish.stamina, fish.stamina_max, fish.stamina_delta);
        }
        fish.fight_depth =
            ClampFishDepth(static_cast<i32>(fish.fight_depth) + fish.pull_vel + static_cast<i32>(fish.reel_nudge));
    }

    // Pull fish away or reel it closer based on depth vs gauge center.
    if (m_state.gauge_center < fish.fight_depth && fish.pull_vel > 0) {
        fish.pos_y -= 0x1000;
        if (fish.depth_z < 0) fish.depth_z += 8;
        if (fish.vel_x < 0 && fish.pos_x <= 0x60000)
            fish.vel_x = -fish.vel_x;
        else if (fish.vel_x > 0 && fish.pos_x > 0x13FFFF)
            fish.vel_x = -fish.vel_x;
        fish.pos_x += fish.vel_x;
    } else if (fish.fight_depth < m_state.gauge_center && m_state.reel_selection < 0) {
        const i32 rise_cells = 0x3E - (fish.pos_y >> 16);
        const i32 drift = (0xF0000 - fish.pos_x) >> 4;
        if (rise_cells != 0) {
            fish.vel_x = std::clamp(drift / rise_cells, -0x1000, 0x1000);
        } else {
            fish.vel_x = 0;
        }
        fish.pos_x += fish.vel_x;
        if (fish.depth_z < 0) fish.depth_z += 8;
        fish.pos_y += 0x1000;
    }

    m_state.lure.pos_x = fish.pos_x;
    m_state.lure.pos_y = fish.pos_y;
}

u64 FishingSim::TotalScore() const noexcept {
    return ComputeTotalFishingScore(Span<const u32>{m_state.best_catches.data(), m_state.best_catches.size()},
                                    !m_limits.IsClassic());
}

u8 FishingSim::CurrentRank() const noexcept {
    return ComputeFishingRank(TotalScore());
}

void FishingSim::PublishFishingEvent(StrID event_id, u8 species_index, u32 value) const {
    if (m_event_bus == nullptr) return;
    m_event_bus->Trigger<FishingEvent>(FishingEvent{
        .event_id = event_id,
        .species_index = species_index,
        .value = value,
    });
}

} // namespace bof3::sim_minigames
