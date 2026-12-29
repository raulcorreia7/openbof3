#include <bof3/assets/formats/emi.hpp>
#include <engine/core/scalars.hpp>

#include "trial.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace {
using core::u16;
using core::u32;
using core::usize;
using namespace bof3::assets::formats;

std::vector<std::byte> RandomBytes(properties::Random& rng, usize n) {
    std::vector<std::byte> out(n);
    for (auto& b : out) b = static_cast<std::byte>(rng.NextU32() & 0xffu);
    return out;
}
usize Aligned(usize n) {
    return (n + kEmiSectorSize - 1) / kEmiSectorSize * kEmiSectorSize;
}
u32 FirstWord(std::span<const std::byte> p) {
    u32 w = 0;
    for (usize i = 0; i < std::min(p.size(), usize{4}); ++i) w |= std::to_integer<u32>(p[i]) << (i * 8);
    return w;
}
usize PayloadSize(properties::Random& rng) {
    const auto m = rng.Range(0, 4);
    if (m == 0) return 0;
    if (m == 1) return static_cast<usize>(rng.Range(1, 64));
    if (m == 2) return kEmiSectorSize - 1;
    const auto sectors = m == 3 ? usize{1} : usize{2};
    return sectors * kEmiSectorSize + static_cast<usize>(rng.Range(0, sectors * 80));
}
bool SameEntry(const EmiEntry& a, const EmiEntry& b) {
    return a.payload == b.payload && a.padding == b.padding && a.size == b.size && a.first_word == b.first_word &&
           a.ram_ptr == b.ram_ptr && a.file_type == b.file_type && a.table_unknown == b.table_unknown;
}
bool SameHeaders(const EmiArchive& a, const EmiArchive& b) {
    return a.version == b.version && a.magic == b.magic && a.header_padding == b.header_padding &&
           a.trailing_padding == b.trailing_padding;
}
} // namespace

namespace properties {
void CheckEmi(Random& rng) {
    const auto count = static_cast<usize>(rng.Range(1, 6));
    EmiArchive arch;
    arch.version = rng.NextU32();
    arch.magic = {std::byte{'M'}, std::byte{'A'}, std::byte{'T'}, std::byte{'H'},
                  std::byte{'_'}, std::byte{'T'}, std::byte{'B'}, std::byte{'L'}};
    arch.header_padding = RandomBytes(rng, kEmiSectorSize - kEmiHeaderSize - count * kEmiTocEntrySize);
    arch.trailing_padding = RandomBytes(rng, kEmiSectorSize * static_cast<usize>(rng.Range(0, 2)));
    for (usize i = 0; i < count; ++i) {
        EmiEntry e;
        e.payload = RandomBytes(rng, PayloadSize(rng));
        e.padding = RandomBytes(rng, Aligned(e.payload.size()) - e.payload.size());
        e.size = static_cast<u32>(e.payload.size());
        e.ram_ptr = rng.NextU32();
        e.first_word = FirstWord(e.payload);
        e.file_type = static_cast<u16>(rng.NextU32() & 0xffffu);
        e.table_unknown = static_cast<u16>(rng.NextU32() & 0xffffu);
        arch.entries.push_back(std::move(e));
    }

    const auto orig = EncodeEmi(arch);
    const auto parsed = ParseEmi(orig);
    Check(SameHeaders(arch, parsed) && parsed.entries.size() == count, "headers and count survive parse");
    usize off = kEmiSectorSize;
    for (usize i = 0; i < count; ++i) {
        Check(parsed.entries[i].offset == off && SameEntry(parsed.entries[i], arch.entries[i]), "entry survives parse");
        off += Aligned(parsed.entries[i].payload.size());
    }
    Check(EncodeEmi(parsed) == orig, "untouched encode-parse-encode is byte stable");

    auto edited = parsed;
    const auto idx = static_cast<usize>(rng.Range(0, count - 1));
    const auto repl = RandomBytes(rng, PayloadSize(rng));
    ReplaceEmiPayload(edited, idx, repl);
    Check(edited.entries[idx].payload == repl && edited.entries[idx].size == repl.size() &&
              edited.entries[idx].first_word == FirstWord(repl),
          "replacement updates entry fields");
    for (usize i = 0; i < count; ++i)
        if (i != idx) Check(SameEntry(edited.entries[i], parsed.entries[i]), "untouched entries stay intact");

    const auto enc = EncodeEmi(edited);
    const auto reparsed = ParseEmi(enc);
    Check(SameHeaders(arch, reparsed) && reparsed.entries.size() == count, "headers stay stable on replace");
    usize exp_sz = kEmiSectorSize;
    for (usize i = 0; i < count; ++i) {
        const auto& exp_p = i == idx ? repl : arch.entries[i].payload;
        const auto& r = reparsed.entries[i];
        Check(r.offset == exp_sz && std::ranges::equal(r.payload, exp_p) && r.size == exp_p.size() &&
                  r.first_word == FirstWord(exp_p) && r.ram_ptr == arch.entries[i].ram_ptr &&
                  r.file_type == arch.entries[i].file_type && r.table_unknown == arch.entries[i].table_unknown &&
                  r.padding.size() == Aligned(exp_p.size()) - exp_p.size() &&
                  (i == idx || r.padding == arch.entries[i].padding),
              "reparsed entry matches layout");
        exp_sz += Aligned(exp_p.size());
    }
    exp_sz += arch.trailing_padding.size();
    Check(enc.size() == exp_sz && enc.size() % kEmiSectorSize == 0 && EncodeEmi(reparsed) == enc,
          "replacement encode-parse-encode is byte stable");
}
} // namespace properties
