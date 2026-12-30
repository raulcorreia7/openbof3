#include "compat/compat_platform.hpp"
#include "compat/psyq/libgpu.h"
#include "gpu/gpu_tag.h"

namespace {

using psx::GPUGetCode;
using psx::GPUSetCode;
using psx::GPUSetLine;
using psx::GPUSetPrim;
using psx::compat::u32;
using psx::compat::u8;

struct PrimSpec {
    u32 words;
    u8 code;
};

constexpr u8 kSemiTransparent = 0x02U;
constexpr u8 kRawTexture = 0x01U;

constexpr PrimSpec kPolyF3{4U, 0x20U};
constexpr PrimSpec kPolyFT3{7U, 0x24U};
constexpr PrimSpec kPolyG3{6U, 0x30U};
constexpr PrimSpec kPolyGT3{9U, 0x34U};
constexpr PrimSpec kPolyF4{5U, 0x28U};
constexpr PrimSpec kPolyFT4{9U, 0x2CU};
constexpr PrimSpec kPolyG4{8U, 0x38U};
constexpr PrimSpec kPolyGT4{12U, 0x3CU};

constexpr PrimSpec kSprt8{3U, 0x74U};
constexpr PrimSpec kSprt16{3U, 0x7CU};
constexpr PrimSpec kSprt{4U, 0x64U};

constexpr PrimSpec kTile1{2U, 0x68U};
constexpr PrimSpec kTile8{2U, 0x70U};
constexpr PrimSpec kTile16{2U, 0x78U};
constexpr PrimSpec kTile{3U, 0x60U};

constexpr PrimSpec kLineF2{3U, 0x40U};
constexpr PrimSpec kLineG2{4U, 0x50U};
constexpr PrimSpec kLineF3{5U, 0x48U};
constexpr PrimSpec kLineG3{7U, 0x58U};
constexpr PrimSpec kLineF4{6U, 0x4CU};
constexpr PrimSpec kLineG4{9U, 0x5CU};

u8 WithFlag(u8 code, u8 flag, int on) noexcept {
    return static_cast<u8>(on != 0 ? (code | flag) : (code & ~flag));
}

} // namespace

// NOLINTBEGIN(readability-identifier-naming)
extern "C" {

void SetPolyF3(POLY_F3* p) {
    GPUSetPrim(p, kPolyF3.words, kPolyF3.code);
}

void SetPolyFT3(POLY_FT3* p) {
    GPUSetPrim(p, kPolyFT3.words, kPolyFT3.code);
}

void SetPolyG3(POLY_G3* p) {
    GPUSetPrim(p, kPolyG3.words, kPolyG3.code);
}

void SetPolyGT3(POLY_GT3* p) {
    GPUSetPrim(p, kPolyGT3.words, kPolyGT3.code);
}

void SetPolyF4(POLY_F4* p) {
    GPUSetPrim(p, kPolyF4.words, kPolyF4.code);
}

void SetPolyFT4(POLY_FT4* p) {
    GPUSetPrim(p, kPolyFT4.words, kPolyFT4.code);
}

void SetPolyG4(POLY_G4* p) {
    GPUSetPrim(p, kPolyG4.words, kPolyG4.code);
}

void SetPolyGT4(POLY_GT4* p) {
    GPUSetPrim(p, kPolyGT4.words, kPolyGT4.code);
}

void SetSprt8(SPRT_8* p) {
    GPUSetPrim(p, kSprt8.words, kSprt8.code);
}

void SetSprt16(SPRT_16* p) {
    GPUSetPrim(p, kSprt16.words, kSprt16.code);
}

void SetSprt(SPRT* p) {
    GPUSetPrim(p, kSprt.words, kSprt.code);
}

void SetTile1(TILE_1* p) {
    GPUSetPrim(p, kTile1.words, kTile1.code);
}

void SetTile8(TILE_8* p) {
    GPUSetPrim(p, kTile8.words, kTile8.code);
}

void SetTile16(TILE_16* p) {
    GPUSetPrim(p, kTile16.words, kTile16.code);
}

void SetTile(TILE* p) {
    GPUSetPrim(p, kTile.words, kTile.code);
}

void SetLineF2(LINE_F2* p) {
    GPUSetPrim(p, kLineF2.words, kLineF2.code);
}

void SetLineG2(LINE_G2* p) {
    GPUSetPrim(p, kLineG2.words, kLineG2.code);
}

void SetLineF3(LINE_F3* p) {
    GPUSetLine(p, kLineF3.words, kLineF3.code);
}

void SetLineG3(LINE_G3* p) {
    GPUSetLine(p, kLineG3.words, kLineG3.code);
}

void SetLineF4(LINE_F4* p) {
    GPUSetLine(p, kLineF4.words, kLineF4.code);
}

void SetLineG4(LINE_G4* p) {
    GPUSetLine(p, kLineG4.words, kLineG4.code);
}

void SetSemiTrans(void* p, int abe) {
    GPUSetCode(p, WithFlag(GPUGetCode(p), kSemiTransparent, abe));
}

void SetShadeTex(void* p, int tge) {
    GPUSetCode(p, WithFlag(GPUGetCode(p), kRawTexture, tge));
}

} // extern "C"
// NOLINTEND(readability-identifier-naming)
