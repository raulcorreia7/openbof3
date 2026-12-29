#include <engine/core/scalars.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/vfs.hpp>

#include "trial.hpp"

#include <algorithm>
#include <array>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using core::i32;
using core::u32;
using core::u64;
using core::usize;
using namespace io;
using properties::Random;

struct RefMount {
    u64 id = 0;
    i32 priority = 0;
    std::vector<NamedBytes> files;
};
using RefModel = std::vector<RefMount>;
using FoundFile = std::pair<Vfs::mount_id, const NamedBytes*>;

std::expected<FoundFile, VfsError> ResolveRef(const RefModel& model, std::string_view path) {
    for (usize i = 0; i < model.size();) {
        const auto prio = model[i].priority;
        std::optional<FoundFile> winner;
        for (; i < model.size() && model[i].priority == prio; ++i) {
            for (const auto& f : model[i].files) {
                if (f.path == path) {
                    if (winner) return std::unexpected(VfsError::Ambiguous);
                    winner = FoundFile{model[i].id, &f};
                }
            }
        }
        if (winner) return *winner;
    }
    return std::unexpected(VfsError::NotFound);
}

std::string Variant(std::string_view path, u32 bits) {
    std::string out = (bits & 4u) ? "./" + std::string(path) : std::string(path);
    if (bits & 1u)
        for (char& c : out) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    if (bits & 2u) std::ranges::replace(out, '/', '\\');
    if (bits & 8u) out += ";1";
    return out;
}

Vfs::mount_id AddRandomMount(Vfs& table, RefModel& model, usize idx, Random& rng) {
    RefMount spec{0, static_cast<i32>(rng.Range(0u, 3u)), {}};
    std::vector<NamedBytes> files;
    auto add = [&](std::string path, u64 low) {
        std::vector<std::byte> bytes(static_cast<usize>(rng.Range(low, low + 7u)));
        for (auto& b : bytes) b = static_cast<std::byte>(rng.NextU32() & 0xFFu);
        files.push_back({Variant(path, rng.NextU32()), bytes});
        spec.files.push_back({std::move(path), std::move(bytes)});
    };
    add(std::string("u") + static_cast<char>('0' + static_cast<int>(idx)), 1u);
    for (std::string_view p : {"a", "b/c", "b/d", "e/f/g"})
        if (rng.Range(0u, 1u) != 0) add(std::string(p), 0u);
    auto made = MakeMemoryMount(std::move(files));
    properties::Check(made.has_value(), "generated mount names are valid");
    spec.id = table.Add(std::move(*made), spec.priority);
    const auto id = spec.id;
    model.insert(std::ranges::find_if(model, [&](const RefMount& m) { return m.priority < spec.priority; }),
                 std::move(spec));
    return id;
}

void CheckTable(const Vfs& table, const RefModel& model, Random& rng) {
    for (std::string_view name : {"u0", "u1", "u2", "u3", "a", "b/c", "b/d", "e/f/g", "z"}) {
        const auto q = Variant(name, rng.NextU32());
        const auto norm = NormalizePath(q);
        properties::Check(norm && *norm == name, "file path normalizes to its key");
        const auto want = ResolveRef(model, name);
        const auto got = table.Resolve(q);
        properties::Check(want ? got && got->mount == want->first && !got->info.directory &&
                                     got->info.size == want->second->bytes.size()
                               : !got && got.error() == want.error(),
                          "resolve matches reference");
    }
    const auto& file = model[0].files.front();
    const auto sz = static_cast<u64>(file.bytes.size());
    const auto off = rng.Range(0u, sz);
    std::array<std::byte, 8> out{};
    const auto read = table.ReadRange(Variant(file.path, rng.NextU32()), off, std::span(out));
    const auto n = static_cast<usize>(std::min<u64>(8u, sz - off));
    properties::Check(
        read && *read == n &&
            std::ranges::equal(std::span(out).first(n), std::span(file.bytes).subspan(static_cast<usize>(off), n)),
        "read_range copies winning bytes");

    std::map<std::string, std::vector<u64>> holders;
    for (const auto& m : model)
        for (const auto& f : m.files) holders[f.path].push_back(m.id);
    std::vector<Vfs::Overlap> expected;
    for (const auto& [path, ids] : holders) {
        const auto found = ResolveRef(model, path);
        std::expected<Vfs::mount_id, VfsError> winner =
            found ? std::expected<Vfs::mount_id, VfsError>{found->first} : std::unexpected(found.error());
        if (ids.size() > 1 || winner != ids.front()) expected.push_back({path, ids, winner});
    }
    const auto overlaps = table.Overlaps();
    properties::Check(overlaps && *overlaps == expected, "overlaps match reference");
}
} // namespace

void properties::CheckVfs(Random& rng) {
    Vfs table;
    RefModel model;
    for (usize i = 0; i < 3; ++i) AddRandomMount(table, model, i, rng);
    CheckTable(table, model, rng);
    const auto victim = model.front();
    const auto expected = victim.files.front().bytes;
    const auto selected = table.SelectFile(Variant(victim.files.front().path, rng.NextU32()));
    properties::Check(selected.has_value() && selected->size() == expected.size(), "anchor selects its file");
    auto source = selected->Open();
    properties::Check(source.has_value(), "selected anchor opens");
    const Vfs snapshot = table;
    properties::Check(table.Remove(victim.id), "live mount removes");
    std::erase_if(model, [&](const RefMount& m) { return m.id == victim.id; });
    AddRandomMount(table, model, 3, rng);
    CheckTable(table, model, rng);
    const auto kept = snapshot.Resolve(victim.files.front().path);
    properties::Check(kept && kept->mount == victim.id, "snapshot keeps removed mount");
    auto same = [&](const ByteSource& s) {
        std::array<std::byte, 8> got{};
        return ReadExact(s, 0, std::as_writable_bytes(std::span(got).first(expected.size()))).has_value() &&
               std::ranges::equal(std::span(got).first(expected.size()), expected);
    };
    properties::Check(same(**source), "open source outlives removal");
    auto reopened = selected->Open();
    properties::Check(reopened && same(**reopened), "selected lease keeps original bytes");
}
