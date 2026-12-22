#include <bof3/domain/cd/lz77_decoder.hpp>
#include <bof3/domain/emi/party_archive.hpp>

#include <cstring>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::cd;
using namespace bof3::domain::emi;

constexpr bof3::u32 kScratchpadBaseAddr = 0x1F800000u;
constexpr bof3::u32 kLz77ContextAddr = 0x800327A0u;
constexpr bof3::usize kSaveEmiLoadedOffset = 0x74Cu;
constexpr bof3::usize kPadHeldOffset = 0u;
constexpr bof3::u32 kHalfwordMask = 0xFFFFu;

using Callback = void (*)(void);

extern "C" {
void* psx_host_ptr(bof3::u32 address);
bof3::u32 psx_guest_addr(const void* ptr);
bof3::i32 session_repeat(bof3::u32 held, bof3::u32 pressed);
void EMI_ArchiveLoad(bof3::u32 emi_id);
bof3::i32 EMI_IsReady(void);
void SYS_ThreadWait(bof3::u32 ticks);
void SYS_ShowFileNotFound(void);

// Callback references for read-only SLUS handler tables.
void CD_Idle(void);
void CD_SetSpeed(void);
void CD_Seek(void);
void CD_OnSeek(void);
void CD_Read(void);
void CD_OnRead(void);
void CD_Pause(void);
void CD_OnPause(void);
void EMI_SectorIdle(void);
void EMI_SectorCopyToScratchpad(void);
void EMI_SectorDecompress(void);
void EMI_SectorUploadImage(void);
void EMI_VABUploadBody(void);
void EMI_DoNothing(void);
void GFX_FadeToBlack(void);
void GFX_FadeFromBlack(void);
void GFX_FadeToBlackFast(void);
void GFX_FadeFromBlackFast(void);
void GFX_FadeToBlackSlow(void);
void GFX_FadeFromBlackSlow(void);
void GFX_FadeToBlackFront(void);
void GFX_FadeFromBlackFront(void);
void GFX_FadeToWhite(void);
void GFX_FadeFromWhite(void);
void GFX_ZoomToBlackSlow(void);
void GFX_ZoomFromBlackSlow(void);
void GFX_StartBlackFade(void);
void GFX_FadeToBlackSlower(void);
void GFX_FadeFromBlackSlower(void);
void GFX_FadeToWhiteSlower(void);
void GFX_FadeFromWhiteSlower(void);
void GFX_ZoomToBlackSlower(void);
void GFX_FadeCameraZoomOut(void);
void GFX_FadeToBlackSlowest(void);
void GFX_SpinToBlack(void);

extern bof3::u8 g_PadStates[];
extern bof3::u8 g_SaveData[];
extern const bof3::u8 g_PartyArchiveMembers[];
} // extern "C"

bof3::u8* host_ptr_u8(bof3::u32 addr) {
    return static_cast<bof3::u8*>(psx_host_ptr(addr));
}

bof3::u8* get_scratch() noexcept {
    return host_ptr_u8(kScratchpadBaseAddr);
}

Lz77Ops lz77_ops() noexcept {
    return Lz77Ops{.host_ptr = &host_ptr_u8, .guest_addr = &psx_guest_addr};
}

bof3::u8 find_party_archive_slot(bof3::u8 a, bof3::u8 b, bof3::u8 c) {
    return find_party_archive(a, b, c, g_SaveData[kSaveEmiLoadedOffset], g_PartyArchiveMembers, get_scratch(),
                              &SYS_ShowFileNotFound);
}

} // namespace

extern "C" {

extern const Callback g_CDStateHandlers[9] = {
    &CD_Idle, &CD_SetSpeed, &CD_Seek, &CD_OnSeek, &CD_Read, &CD_OnRead, &CD_Pause, &CD_OnPause, &CD_Idle,
};
extern const bof3::uptr g_EmiRingSteps[6] = {
    reinterpret_cast<bof3::uptr>(&EMI_SectorIdle),       reinterpret_cast<bof3::uptr>(&EMI_SectorCopyToScratchpad),
    reinterpret_cast<bof3::uptr>(&EMI_SectorDecompress), reinterpret_cast<bof3::uptr>(&EMI_SectorUploadImage),
    reinterpret_cast<bof3::uptr>(&EMI_VABUploadBody),    reinterpret_cast<bof3::uptr>(&EMI_DoNothing),
};
extern const bof3::u8 g_UIIconClutColumns[24] = {
    0x08u, 0x09u, 0x08u, 0x09u, 0x08u, 0x08u, 0x08u, 0x08u, 0x08u, 0x09u, 0x09u, 0x09u,
    0x08u, 0x08u, 0x09u, 0x09u, 0x08u, 0x09u, 0x09u, 0x09u, 0x09u, 0x00u, 0x00u, 0x00u,
};

extern const char g_SysMissingFileText[16] = "FILE NOT FOUND";
extern const char g_SysFileIdFormat[20] = "ID %02X/%02X/%02X";
extern const bof3::u32 g_SysRamSizes[4] = {0x00200000u, 0x00200000u, 0x00200000u, 0x00200000u};
extern const bof3::i32 g_SysZeroVector[4] = {0, 0, 0, 0};

extern const Callback g_UIModeLocals[21] = {
    &GFX_FadeToBlack,         &GFX_FadeFromBlack,     &GFX_FadeToBlackFast,     &GFX_FadeFromBlackFast,
    &GFX_FadeToBlackSlow,     &GFX_FadeFromBlackSlow, &GFX_FadeToBlackFront,    &GFX_FadeFromBlackFront,
    &GFX_FadeToWhite,         &GFX_FadeFromWhite,     &GFX_ZoomToBlackSlow,     &GFX_ZoomFromBlackSlow,
    &GFX_StartBlackFade,      &GFX_FadeToBlackSlower, &GFX_FadeFromBlackSlower, &GFX_FadeToWhiteSlower,
    &GFX_FadeFromWhiteSlower, &GFX_ZoomToBlackSlower, &GFX_FadeCameraZoomOut,   &GFX_FadeToBlackSlowest,
    &GFX_SpinToBlack,
};

extern const char g_LogoExePath[20] = "\\LOGO\\LOGO.EXE;1\0\0\0";
extern const char g_ExceptionStrings[0x17C] = "EXCEPTION\0\0\0"
                                              "CAUS\0\0\0\0"
                                              "SR\0\0"
                                              "MDLO\0\0\0\0"
                                              "MDHI\0\0\0\0"
                                              "EPC\0"
                                              "RA\0\0"
                                              "FP\0\0"
                                              "SP\0\0"
                                              "GP\0\0"
                                              "K1\0\0"
                                              "K0\0\0"
                                              "T9\0\0"
                                              "T8\0\0"
                                              "S7\0\0"
                                              "S6\0\0"
                                              "S5\0\0"
                                              "S4\0\0"
                                              "S3\0\0"
                                              "S2\0\0"
                                              "S1\0\0"
                                              "S0\0\0"
                                              "T7\0\0"
                                              "T6\0\0"
                                              "T5\0\0"
                                              "T4\0\0"
                                              "T3\0\0"
                                              "T2\0\0"
                                              "T1\0\0"
                                              "T0\0\0"
                                              "A3\0\0"
                                              "A2\0\0"
                                              "A1\0\0"
                                              "A0\0\0"
                                              "V1\0\0"
                                              "V0\0\0"
                                              "AT\0\0"
                                              "ZERO\0\0\0\0"
                                              "ARITHMETIC OVERFLOW\0"
                                              "COPROCESSOR UNSABLE\0"
                                              "RESERVED INSTRUCTION\0\0\0\0"
                                              "BREAK INSTRUCTION\0\0\0"
                                              "SYSCALL\0"
                                              "BUS ERROR ON DATA\0\0\0"
                                              "BUS ERROR ON INSTRUCTION\0\0\0\0"
                                              "ADDRESS ERROR ON STORE\0\0"
                                              "ADDRESS ERROR ON LOAD\0\0\0"
                                              "\0\0\0\0"
                                              "INTERRRUPT\0";
extern const char g_ExceptionHexFormat[8] = "%08X\0\0\0";

extern const char g_SlusBuildStamp[36] = "CAPCOMMar 26 199809:43:00CAPCOM0000";
extern const void* const g_ExceptionNames[37] = {
    g_ExceptionStrings + 0xA8, g_ExceptionStrings + 0xA4, g_ExceptionStrings + 0xA0, g_ExceptionStrings + 0x9C,
    g_ExceptionStrings + 0x98, g_ExceptionStrings + 0x94, g_ExceptionStrings + 0x90, g_ExceptionStrings + 0x8C,
    g_ExceptionStrings + 0x88, g_ExceptionStrings + 0x84, g_ExceptionStrings + 0x80, g_ExceptionStrings + 0x7C,
    g_ExceptionStrings + 0x78, g_ExceptionStrings + 0x74, g_ExceptionStrings + 0x70, g_ExceptionStrings + 0x6C,
    g_ExceptionStrings + 0x68, g_ExceptionStrings + 0x64, g_ExceptionStrings + 0x60, g_ExceptionStrings + 0x5C,
    g_ExceptionStrings + 0x58, g_ExceptionStrings + 0x54, g_ExceptionStrings + 0x50, g_ExceptionStrings + 0x4C,
    g_ExceptionStrings + 0x48, g_ExceptionStrings + 0x44, g_ExceptionStrings + 0x40, g_ExceptionStrings + 0x3C,
    g_ExceptionStrings + 0x38, g_ExceptionStrings + 0x34, g_ExceptionStrings + 0x30, g_ExceptionStrings + 0x2C,
    g_ExceptionStrings + 0x28, g_ExceptionStrings + 0x20, g_ExceptionStrings + 0x18, g_ExceptionStrings + 0x14,
    g_ExceptionStrings + 0x0C,
};
extern const void* const g_ExceptionTitle = g_ExceptionStrings;
extern const void* const g_ExceptionCauseNames[13] = {
    g_ExceptionStrings + 0x170, g_ExceptionStrings + 0x16C, g_ExceptionStrings + 0x16C, g_ExceptionStrings + 0x16C,
    g_ExceptionStrings + 0x154, g_ExceptionStrings + 0x13C, g_ExceptionStrings + 0x120, g_ExceptionStrings + 0x10C,
    g_ExceptionStrings + 0x104, g_ExceptionStrings + 0x0F0, g_ExceptionStrings + 0x0D8, g_ExceptionStrings + 0x0C4,
    g_ExceptionStrings + 0x0B0,
};

bof3::i32 INPUT_GetRepeatedButtons(bof3::i32 button_mask) {
    return session_repeat(read_at<bof3::u16>(g_PadStates, kPadHeldOffset),
                          static_cast<bof3::u32>(button_mask) & kHalfwordMask);
}

bof3::u8* LZ77_CopyBytes(bof3::u8* dest, const bof3::u8* src, bof3::u32 count) {
    return lz77_copy_bytes(dest, src, count);
}

void LZ77_DecodeBegin(bof3::u8* dest) {
    lz77_decode_begin(lz77_ops(), host_ptr_u8(kLz77ContextAddr), dest);
}

bof3::i32 LZ77_DecodeStep(void) {
    return lz77_decode_step(lz77_ops(), host_ptr_u8(kLz77ContextAddr));
}

void EMI_ArchiveLoadFamily(bof3::u8 index, bof3::u8 family) {
    load_emi_family(index, family, g_SaveData + kSaveEmiLoadedOffset, &EMI_ArchiveLoad);
}

void EMI_PartyLoadCode(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c) {
    const bof3::u8 slot = find_party_archive_slot(member_a, member_b, member_c);
    if ((g_SaveData[kSaveEmiLoadedOffset] & kEmiLoadedMask) != slot) {
        EMI_ArchiveLoadFamily(slot, kEmiFamilyPlp);
    }
}

void EMI_PartyLoad(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c, bof3::u8 family) {
    const bof3::u8 slot = find_party_archive_slot(member_a, member_b, member_c);
    const bof3::u8 hint = g_SaveData[kSaveEmiLoadedOffset];
    if (family != 0u) {
        if (hint == slot) return;
    } else if (hint == static_cast<bof3::u8>(slot | kEmiLoadedPlBit)) {
        return;
    }
    EMI_ArchiveLoadFamily(slot, family);
}

void EMI_PartyLoadArchives(bof3::u8 member_a, bof3::u8 member_b, bof3::u8 member_c, bof3::u8 family) {
    if (family == 0u) {
        EMI_PartyLoadCode(member_a, member_b, member_c);
        while (EMI_IsReady() == 0) SYS_ThreadWait(1u);
    }
    EMI_PartyLoad(member_a, member_b, member_c, family);
    while (EMI_IsReady() == 0) SYS_ThreadWait(1u);
}

} // extern "C"
