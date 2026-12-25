#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/memcard.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/formats/vab.hpp>

#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef OPENBOF_GOLDEN_DIR_ENV
constexpr const char* kConfiguredGoldenDirEnv = OPENBOF_GOLDEN_DIR_ENV;
#else
constexpr const char* kConfiguredGoldenDirEnv = "OPENBOF_GOLDEN_DIR";
#endif

namespace {

using namespace bof3::assets::formats;

const char* GoldenDir() noexcept {
    if (const char* preferred = std::getenv("OPENBOF_GOLDEN_DIR"); preferred && *preferred) {
        return preferred;
    }
    if (const char* configured = std::getenv(kConfiguredGoldenDirEnv); configured && *configured) {
        return configured;
    }
    return nullptr;
}

std::vector<std::byte> ReadFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    REQUIRE_MESSAGE(in.is_open(), path.string());
    const auto size = in.tellg();
    REQUIRE(size >= 0);
    std::vector<std::byte> bytes(static_cast<usize>(size));
    in.seekg(0, std::ios::beg);
    if (!bytes.empty()) {
        in.read(reinterpret_cast<char*>(bytes.data()), size);
        REQUIRE(in.good());
    }
    return bytes;
}

} // namespace

TEST_CASE("bof3_retail_golden" * doctest::skip(GoldenDir() == nullptr)) {
    const std::filesystem::path root = GoldenDir();

    const auto blank = ReadFile(root / "memcard_blank.mcr");
    REQUIRE(blank.size() == kMemcardSize);
    CHECK(ValidateMemcard(blank));
    CHECK(blank == MakeBlankMemcard());
    CHECK(MemcardFrameChecksum(std::span<const std::byte, kMemcardFrameSize>(blank.data(), kMemcardFrameSize)) == 14U);
    CHECK(MemcardFrameChecksum(std::span<const std::byte, kMemcardFrameSize>(blank.data() + kMemcardFrameSize,
                                                                             kMemcardFrameSize)) == 160U);

    const auto one_slot = ReadFile(root / "memcard_one_slot.mcr");
    REQUIRE(one_slot.size() == kMemcardSize);
    CHECK(ValidateMemcard(one_slot));
    const auto slot1 = ReadMemcardSlot(one_slot, 1U);
    CHECK(slot1.info.occupied);
    CHECK(slot1.info.filename == "BASLUS-00422TEST");
    CHECK(slot1.info.size == kMemcardBlockSize);
    CHECK(slot1.info.next_block == kMemcardNextBlockEnd);
    CHECK(MemcardFrameChecksum(std::span<const std::byte, kMemcardFrameSize>(one_slot.data() + kMemcardFrameSize,
                                                                             kMemcardFrameSize)) == 100U);

    auto recreated = MakeBlankMemcard();
    WriteMemcardSlot(recreated, 1U, "BASLUS-00422TEST");
    CHECK(recreated == one_slot);

    const auto emi_bytes = ReadFile(root / "synthetic.emi");
    CHECK(emi_bytes.size() == 6144U);
    const auto emi = ParseEmi(emi_bytes);
    CHECK(emi.version == 0U);
    CHECK(std::string_view(reinterpret_cast<const char*>(emi.magic.data()), emi.magic.size()) == "MATH_TBL");
    REQUIRE(emi.entries.size() == 2U);
    CHECK(emi.entries[0].size == 192U);
    CHECK(emi.entries[0].ram_ptr == 0x80010000U);
    CHECK(emi.entries[0].file_type == 0U);
    CHECK(emi.entries[1].size == 256U);
    CHECK(emi.entries[1].ram_ptr == 0x80020000U);
    CHECK(emi.entries[1].file_type == 0U);
    CHECK(EncodeEmi(emi) == emi_bytes);

    const auto tim_bytes = ReadFile(root / "synthetic.tim");
    CHECK(tim_bytes.size() == 192U);
    const auto tim = DecodeTim(tim_bytes);
    CHECK(tim.mode == TimMode::Indexed4);
    REQUIRE(tim.clut.has_value());
    CHECK(tim.clut->width == 16U);
    CHECK(tim.clut->height == 1U);
    CHECK(tim.image.width == 4U);
    CHECK(tim.image.height == 16U);
    CHECK(EncodeTim(tim) == tim_bytes);

    const auto vh_bytes = ReadFile(root / "synthetic.vh");
    const auto vb_bytes = ReadFile(root / "synthetic.vb");
    CHECK(vh_bytes.size() == 3104U);
    CHECK(vb_bytes.size() == 32U);
    const auto header = ParseVabHeader(vh_bytes);
    const auto body = ParseVabBody(vb_bytes);
    CHECK_NOTHROW(ValidateBank(header, body));
    CHECK(header.blocks.size() == 1U);
    CHECK(header.tone_count == 1U);
    CHECK(header.sample_count == 1U);
    CHECK(body.frames.size() == 2U);
    CHECK(EncodeVabHeader(header) == vh_bytes);
    CHECK(EncodeVabBody(body) == vb_bytes);
}
