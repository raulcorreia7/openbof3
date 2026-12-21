#include <content/retail/registry.hpp>
#include <content/retail/vab.hpp>
#include <foundation/base/scalars.hpp>

#include "../corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <set>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector<byte> bytes(3104);
    bytes[0] = byte{'p'};
    bytes[1] = byte{'B'};
    bytes[2] = byte{'A'};
    bytes[3] = byte{'V'};
    bytes[4] = byte{7};
    bytes[12] = byte{0x30};
    bytes[13] = byte{0x0c};
    bytes[18] = bytes[20] = bytes[22] = byte{1};
    bytes[64] = byte{1};
    bytes[2080 + 20] = byte{2};
    bytes[2080 + 22] = byte{1};
    bytes[2594] = byte{2};
    bytes.back() = byte{0xfe};
    auto header = parse_vab_header(bytes);
    require(header.blocks.at(0)[0].sample == 1 && encode_vab_header(header) == bytes, "tone or padding");
    std::vector<byte> audio(16);
    audio[0] = byte{0x4c};
    audio[1] = byte{7};
    audio.back() = byte{0xa5};
    auto body = parse_vab_body(audio);
    validate_bank(header, body);
    require(encode_vab_body(body) == audio, "ADPCM bytes");
    reject([&] { validate_bank(header, VabBody{}); });
    for (auto offset : {0, 4, 12, 18, 20, 22, 64, 2100, 2594}) {
        auto bad = bytes;
        bad[offset] ^= byte{1};
        reject([&] { parse_vab_header(bad); });
    }
    audio[0] = byte{0x50};
    reject([&] { parse_vab_body(audio); });
    audio[0] = byte{};
    audio.pop_back();
    reject([&] { parse_vab_body(audio); });
}

void retail(const Disc& bin) {
    const auto& vh = find_format("vab-header");
    const auto& vb = find_format("vab-body");
    foundation::scalars::u32 pairs = 0;
    foundation::scalars::u32 bodies = 0;
    foundation::scalars::u32 tones = 0;
    foundation::scalars::u32 samples = 0;
    archives(bin, [&](EmiArchive& archive) {
        auto before = pairs;
        std::set<u32> paired;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (vb.probe(input)) ++bodies;
            if (!vh.probe(input)) continue;
            require(paired.insert(input.address).second, "duplicate header load argument");
            auto match = std::ranges::find_if(archive.entries, [&](auto& e) {
                return e.ram_ptr == input.address && vb.probe({e.payload, e.file_type, e.ram_ptr});
            });
            require(match != archive.entries.end(), "missing bank body");
            auto h = vh.decode(input);
            auto b = vb.decode({match->payload, match->file_type, match->ram_ptr});
            const auto& header = std::any_cast<const VabHeader&>(h);
            validate_bank(header, std::any_cast<const VabBody&>(b));
            tones += header.tone_count;
            samples += header.sample_count;
            entry.payload = vh.encode(h);
            match->payload = vb.encode(b);
            ++pairs;
        }
        return before != pairs;
    });
    require(pairs == 1020 && bodies == pairs && tones == 21112 && samples == 8385, "bank coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_vab") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_vab" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
