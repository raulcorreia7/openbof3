#include <content/retail/actors.hpp>
#include <content/retail/script.hpp>

#include "entries.hpp"

#include <algorithm>
#include <doctest/doctest.h>

using namespace content::retail;
using namespace corpus;
using std::byte;

namespace {

void synthetic() {
    std::vector bytes{byte{1}, byte{},     byte{},  byte{},  byte{3}, byte{1},
                      byte{4}, byte{0xaf}, byte{7}, byte{8}, byte{9}, byte{2}};
    auto table = parse_actors(bytes);
    auto actor = table.actors.at(0);
    require(actor.id == 259 && actor.clut_select == 0xaf04 && actor.script_section == 2, "actor fields");
    require(encode_actors(table) == bytes, "clut high byte");
    table.validate_sections(3);
    reject([&] { table.validate_sections(2); });
    reject([&] { parse_actors(std::span(bytes).first(11)); });
    reject([&] { encode_actors({std::vector<ActorDefinition>(256)}); });
    bytes.resize(4 + 8 * 256);
    bytes[0] = byte{};
    bytes[1] = byte{1};
    reject([&] { parse_actors(bytes); });
}

void retail(const Disc& bin) {
    const auto& format = find_format("area-actors");
    std::size_t count = 0;
    archives(bin, [&](EmiArchive& archive) {
        auto before = count;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (!format.probe(input)) continue;
            auto decoded = format.decode(input);
            const auto& table = std::any_cast<const ActorTable&>(decoded);
            auto script = std::ranges::find(archive.entries, 0x800d3800u, &EmiEntry::ram_ptr);
            require(script != archive.entries.end(), "missing area script");
            auto scripts = parse_script(script->payload);
            table.validate_sections(scripts.sections().size());
            entry.payload = format.encode(decoded);
            ++count;
        }
        return before != count;
    });
    require(count == 200, "actor coverage");
}

} // namespace

TEST_CASE("sdk_content_retail_actors") {
    CHECK_NOTHROW(synthetic());
}

TEST_CASE("sdk_content_disc_retail_actors" * doctest::skip(corpus::directory() == nullptr)) {
    CHECK_NOTHROW(retail(corpus::disc()));
}
