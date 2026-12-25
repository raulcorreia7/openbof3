#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/script.hpp>

#include "entries.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace bof3::assets::formats;
using namespace corpus;
using std::byte;

namespace {

void Synthetic() {
    std::vector bytes{byte{1}, byte{},     byte{},  byte{},  byte{3}, byte{1},
                      byte{4}, byte{0xaf}, byte{7}, byte{8}, byte{9}, byte{2}};
    auto table = ParseActors(bytes);
    auto actor = table.actors.at(0);
    Require(actor.id == 259 && actor.clut_select == 0xaf04 && actor.script_section == 2, "actor fields");
    Require(EncodeActors(table) == bytes, "clut high byte");
    table.ValidateSections(3);
    Reject([&] { table.ValidateSections(2); });
    Reject([&] { ParseActors(std::span(bytes).first(11)); });
    Reject([&] { EncodeActors({std::vector<ActorDefinition>(256)}); });
    bytes.resize(4 + 8 * 256);
    bytes[0] = byte{};
    bytes[1] = byte{1};
    Reject([&] { ParseActors(bytes); });
}

void Retail(const Disc& bin) {
    const auto& format = FindFormat("area-actors");
    usize count = 0;
    Archives(bin, [&](EmiArchive& archive) {
        auto before = count;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (!format.probe(input)) continue;
            auto decoded = format.decode(input);
            const auto& table = std::any_cast<const ActorTable&>(decoded);
            auto script = std::ranges::find(archive.entries, 0x800d3800u, &EmiEntry::ram_ptr);
            Require(script != archive.entries.end(), "missing area script");
            auto scripts = ParseScript(script->payload);
            table.ValidateSections(scripts.Sections().size());
            entry.payload = format.encode(decoded);
            ++count;
        }
        return before != count;
    });
    Require(count == 200, "actor coverage");
}

} // namespace

TEST_CASE("bof3_retail_actors") {
    CHECK_NOTHROW(Synthetic());
}

TEST_CASE("bof3_retail_disc_actors" * doctest::skip(corpus::Directory() == nullptr)) {
    CHECK_NOTHROW(Retail(corpus::OpenDisc()));
}
