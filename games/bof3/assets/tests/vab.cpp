#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/formats/vab.hpp>
#include <engine/core/scalars.hpp>

#include "corpus.hpp"

#include <algorithm>
#include <doctest/doctest.h>
#include <set>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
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
    auto header = ParseVabHeader(bytes);
    Require(header.blocks.at(0)[0].sample == 1 && EncodeVabHeader(header) == bytes, "tone or padding");
    std::vector<byte> audio(16);
    audio[0] = byte{0x4c};
    audio[1] = byte{7};
    audio.back() = byte{0xa5};
    auto body = ParseVabBody(audio);
    ValidateBank(header, body);
    ValidateBank(header, std::span<const byte>{audio});
    ValidateVabBodyBytes(audio);
    Require(EncodeVabBody(body) == audio, "ADPCM bytes");
    Reject([&] { ValidateBank(header, VabBody{}); });
    Reject([&] { ValidateBank(header, std::span<const byte>{}); });
    for (auto offset : {0, 4, 12, 18, 20, 22, 64, 2100, 2594}) {
        auto bad = bytes;
        bad[offset] ^= byte{1};
        Reject([&] { ParseVabHeader(bad); });
    }
    audio[0] = byte{0x50};
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });
    audio[0] = byte{};
    audio.pop_back();
    Reject([&] { ParseVabBody(audio); });
    Reject([&] { ValidateVabBodyBytes(audio); });
}

void Retail(const Disc& bin) {
    const auto& vh = FindFormat("vab-header");
    const auto& vb = FindFormat("vab-body");
    core::u32 pairs = 0;
    core::u32 bodies = 0;
    core::u32 tones = 0;
    core::u32 samples = 0;
    Archives(bin, [&](EmiArchive& archive) {
        auto before = pairs;
        std::set<u32> paired;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (vb.probe(input)) ++bodies;
            if (!vh.probe(input)) continue;
            Require(paired.insert(input.address).second, "duplicate header load argument");
            auto match = std::ranges::find_if(archive.entries, [&](auto& e) {
                return e.ram_ptr == input.address && vb.probe({e.payload, e.file_type, e.ram_ptr});
            });
            Require(match != archive.entries.end(), "missing bank body");
            auto h = vh.decode(input);
            auto b = vb.decode({match->payload, match->file_type, match->ram_ptr});
            const auto& header = std::any_cast<const VabHeader&>(h);
            ValidateBank(header, std::any_cast<const VabBody&>(b));
            tones += header.tone_count;
            samples += header.sample_count;
            entry.payload = vh.encode(h);
            match->payload = vb.encode(b);
            ++pairs;
        }
        return before != pairs;
    });
    Require(pairs == 1020 && bodies == pairs && tones == 21112 && samples == 8385, "bank coverage");
}

} // namespace

TEST_CASE("bof3_retail_vab") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_vab" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
