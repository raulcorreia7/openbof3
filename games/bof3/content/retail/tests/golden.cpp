#include <bof3/content/retail/emi.hpp>
#include <bof3/content/retail/memcard.hpp>
#include <bof3/content/retail/texture.hpp>
#include <bof3/content/retail/vab.hpp>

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

using namespace bof3::retail;

const char* golden_dir() noexcept {
    if (const char* preferred = std::getenv("OPENBOF_GOLDEN_DIR"); preferred && *preferred) {
        return preferred;
    }
    if (const char* configured = std::getenv(kConfiguredGoldenDirEnv); configured && *configured) {
        return configured;
    }
    return nullptr;
}

std::vector<std::byte> read_file(const std::filesystem::path& path) {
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

TEST_CASE("bof3_retail_golden" * doctest::skip(golden_dir() == nullptr)) {
    const std::filesystem::path root = golden_dir();

    const auto blank = read_file(root / "memcard_blank.mcr");
    REQUIRE(blank.size() == memcard_size);
    CHECK(validate_memcard(blank));
    CHECK(blank == make_blank_memcard());
    CHECK(memcard_frame_checksum(std::span<const std::byte, memcard_frame_size>(blank.data(), memcard_frame_size)) ==
          14U);
    CHECK(memcard_frame_checksum(std::span<const std::byte, memcard_frame_size>(blank.data() + memcard_frame_size,
                                                                                memcard_frame_size)) == 160U);

    const auto one_slot = read_file(root / "memcard_one_slot.mcr");
    REQUIRE(one_slot.size() == memcard_size);
    CHECK(validate_memcard(one_slot));
    const auto slot1 = read_memcard_slot(one_slot, 1U);
    CHECK(slot1.info.occupied);
    CHECK(slot1.info.filename == "BASLUS-00422TEST");
    CHECK(slot1.info.size == memcard_block_size);
    CHECK(slot1.info.next_block == memcard_next_block_end);
    CHECK(memcard_frame_checksum(std::span<const std::byte, memcard_frame_size>(one_slot.data() + memcard_frame_size,
                                                                                memcard_frame_size)) == 100U);

    auto recreated = make_blank_memcard();
    write_memcard_slot(recreated, 1U, "BASLUS-00422TEST");
    CHECK(recreated == one_slot);

    const auto emi_bytes = read_file(root / "synthetic.emi");
    CHECK(emi_bytes.size() == 6144U);
    const auto emi = parse_emi(emi_bytes);
    CHECK(emi.version == 0U);
    CHECK(std::string_view(reinterpret_cast<const char*>(emi.magic.data()), emi.magic.size()) == "MATH_TBL");
    REQUIRE(emi.entries.size() == 2U);
    CHECK(emi.entries[0].size == 192U);
    CHECK(emi.entries[0].ram_ptr == 0x80010000U);
    CHECK(emi.entries[0].file_type == 0U);
    CHECK(emi.entries[1].size == 256U);
    CHECK(emi.entries[1].ram_ptr == 0x80020000U);
    CHECK(emi.entries[1].file_type == 0U);
    CHECK(encode_emi(emi) == emi_bytes);

    const auto tim_bytes = read_file(root / "synthetic.tim");
    CHECK(tim_bytes.size() == 192U);
    const auto tim = decode_tim(tim_bytes);
    CHECK(tim.mode == TimMode::indexed4);
    REQUIRE(tim.clut.has_value());
    CHECK(tim.clut->width == 16U);
    CHECK(tim.clut->height == 1U);
    CHECK(tim.image.width == 4U);
    CHECK(tim.image.height == 16U);
    CHECK(encode_tim(tim) == tim_bytes);

    const auto vh_bytes = read_file(root / "synthetic.vh");
    const auto vb_bytes = read_file(root / "synthetic.vb");
    CHECK(vh_bytes.size() == 3104U);
    CHECK(vb_bytes.size() == 32U);
    const auto header = parse_vab_header(vh_bytes);
    const auto body = parse_vab_body(vb_bytes);
    CHECK_NOTHROW(validate_bank(header, body));
    CHECK(header.blocks.size() == 1U);
    CHECK(header.tone_count == 1U);
    CHECK(header.sample_count == 1U);
    CHECK(body.frames.size() == 2U);
    CHECK(encode_vab_header(header) == vh_bytes);
    CHECK(encode_vab_body(body) == vb_bytes);
}
