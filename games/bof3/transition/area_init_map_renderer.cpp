#include <bof3/domain/actor/actor_navigation.hpp>
#include <bof3/domain/actor/actor_pool.hpp>

#include <cstring>

namespace {

namespace actor = bof3::domain::actor;

constexpr bof3::u32 kMapBundleBaseAddr = 0x80104000u;
constexpr bof3::usize kPolyFt4Size = 0x2Cu;
constexpr bof3::usize kAreaCellSize = 0x04u;

extern "C" {
void* psx_host_ptr(bof3::u32 address);
void Port_ResetFieldCamera(void);
void SetGeomScreen(bof3::i32 h);
void SetGeomOffset(bof3::i32 ofx, bof3::i32 ofy);
void SetBackColor(bof3::i32 rbk, bof3::i32 gbk, bof3::i32 bbk);
void SetPolyFT4(void* p);
void SetShadeTex(void* p, bof3::i32 tge);
bof3::i32 Area_HeightSample(bof3::i32 x, bof3::i32 y);
void Area_CellGet(bof3::i32 row, bof3::i32 col, void* cell);
void Area_BundleApplyObjects(void);
void Area_BundleRunOpcodes(void);
void Area_CellIndex(void);

extern bof3::u8 g_GameArea[];
extern bof3::u8 g_AreaCamera[];
extern bof3::u8 g_AreaCameraMotion[];
extern bof3::u8 g_AreaMap[];
extern bof3::u8 g_AreaBackdropFlags;
extern bof3::u8 g_AreaCellPacketCount;
extern bof3::u16 g_AreaTileRemainderX;
extern bof3::u16 g_AreaTileRemainderY;
extern bof3::u8 g_AreaHeightOffsetEnabled;
extern bof3::u8 g_AreaSceneMode;
extern bof3::u8 g_AreaCellPrims[];
extern bof3::u8 g_AreaCells[];
extern bof3::u16 g_AreaCellPrimFreeSlots[];
extern bof3::u16 g_AreaCellPrimFreeIndex;
} // extern "C"

} // namespace

extern "C" {

void Area_InitMapRenderer(void) {
    Port_ResetFieldCamera();
    SetGeomScreen(1000);
    SetGeomOffset(160, 120);
    SetBackColor(120, 120, 120);
    for (bof3::usize row = 0; row < actor::kAreaCellCapacity; ++row) {
        for (bof3::usize i = 0; i < 2u; ++i) {
            auto* prim = g_AreaCellPrims + (row * 2u + i) * kPolyFt4Size;
            SetPolyFT4(prim);
            SetShadeTex(prim, 0);
            actor::write_at<bof3::u16>(prim, 0x22u, 0u);
            actor::write_at<bof3::u16>(prim, 0x2Au, 0u);
        }
    }
    const bof3::i16 angle[4]{-682, 0, actor::kAngle45, 0};
    std::memcpy(g_AreaCamera + 0x00u, angle, 6u);
    std::memcpy(g_AreaCamera + 0x08u, angle, 8u);
    for (bof3::usize i = 0; i < 2u; ++i) {
        auto* prim = g_AreaCellPrims + i * kPolyFt4Size;
        std::memset(prim + 0x0Cu, 0, 4u);
        std::memset(prim + 0x14u, 0, 4u);
        std::memset(prim + 0x1Cu, 0, 4u);
        std::memset(prim + 0x24u, 0, 4u);
    }
    actor::write_at<bof3::i16>(g_AreaCameraMotion, 0x00u, 0);
    actor::write_at<bof3::i16>(g_AreaCameraMotion, 0x02u, 0);
    actor::write_at<bof3::i16>(g_AreaCameraMotion, 0x04u, 0);
    const auto tx = actor::read_at<bof3::i32>(g_AreaCamera, 0x30u);
    const auto ty = actor::read_at<bof3::i32>(g_AreaCamera, 0x34u);
    actor::write_at<bof3::i32>(g_AreaCamera, 0x38u, 0x7FFF - (tx >> 8));
    actor::write_at<bof3::i32>(g_AreaCamera, 0x3Cu, 0x8000 - (ty >> 8));
    actor::write_at<bof3::i16>(g_AreaMap, 0x08u, static_cast<bof3::i16>((tx >> 16) - 24));
    actor::write_at<bof3::i16>(g_AreaMap, 0x0Au, static_cast<bof3::i16>((ty >> 16) + 3));
    const auto req_flags = g_GameArea[0x02u];
    const bof3::i32 height = ((req_flags & actor::kAreaFlagFishing) != 0u) ? 0 : Area_HeightSample(tx, ty);
    actor::write_at<bof3::i32>(g_AreaCamera, 0x40u, height);
    g_AreaBackdropFlags = ((req_flags & actor::kAreaFlagWorldMap) != 0u) ? 0x80u : 0u;
    g_AreaCellPacketCount = 0u;
    auto* bundle = static_cast<bof3::u8*>(psx_host_ptr(kMapBundleBaseAddr));
    const auto scroll = actor::read_at<bof3::i16>(bundle, 0x1Eu);
    g_AreaTileRemainderY = (scroll != 0) ? static_cast<bof3::u16>(scroll) : static_cast<bof3::u16>(-height * 2);
    g_AreaTileRemainderX = 0u;
    actor::write_at<bof3::i16>(g_AreaCameraMotion, 0x06u, 0);
    actor::write_at<bof3::i16>(g_AreaCameraMotion, 0x08u, 0);
    g_AreaHeightOffsetEnabled = 0u;
    g_AreaSceneMode = 0u;
    g_AreaCameraMotion[0x0Bu] = 3u;
    const auto code_off = static_cast<bof3::usize>(actor::read_at<bof3::u16>(bundle, 0x14u)) * 4u;
    actor::write_at<bof3::u8*>(g_AreaMap, 0x00u, bundle + code_off);
    for (bof3::usize r = 0u; r < actor::kAreaCellGridRows; ++r) {
        for (bof3::usize c = 0u; c < actor::kAreaCellGridCols; ++c) {
            auto* cell = g_AreaCells + (r * actor::kAreaCellGridCols + c) * kAreaCellSize;
            actor::write_at<bof3::u16>(cell, 2u, 0u);
            Area_CellGet(static_cast<bof3::i32>(r), static_cast<bof3::i32>(c), cell);
        }
    }
    for (bof3::i32 r = static_cast<bof3::i32>(actor::kAreaCellCapacity) - 1; r >= 0; --r) {
        g_AreaCellPrimFreeSlots[r] = static_cast<bof3::u16>(r);
    }
    g_AreaCellPrimFreeIndex = 1u;
    actor::write_at<bof3::u16>(g_AreaMap, 0x0Cu, 0x1Bu);
    actor::write_at<bof3::u16>(g_AreaMap, 0x0Eu, 0x37u);
    Area_BundleApplyObjects();
    Area_BundleRunOpcodes();
    Area_CellIndex();
}

} // extern "C"
