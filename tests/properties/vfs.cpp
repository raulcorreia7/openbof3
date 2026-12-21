#include <foundation/base/scalars.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/vfs.hpp>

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
using foundation::scalars::i32;
using foundation::scalars::u32;
using foundation::scalars::u64;
using foundation::scalars::usize;
using namespace foundation::io;
using properties::Random;
using u64 = u64;

struct ref_mount {
    u64 id = 0;
    i32 priority = 0;
    std::vector<named_bytes> files;
};
using ref_model = std::vector<ref_mount>;
using found_file = std::pair<vfs::mount_id, const named_bytes*>;

const named_bytes* file_at(const ref_mount& m, std::string_view path) {
    for (const auto& f : m.files)
        if (f.path == path) return &f;
    return nullptr;
}

std::expected<found_file, vfs_error> resolve_ref(const ref_model& model, std::string_view path) {
    for (usize i = 0; i < model.size();) {
        const auto priority = model[i].priority;
        std::optional<found_file> winner;
        for (; i < model.size() && model[i].priority == priority; ++i)
            if (const auto* f = file_at(model[i], path)) {
                if (winner) return std::unexpected(vfs_error::ambiguous);
                winner = found_file{model[i].id, f};
            }
        if (winner) return *winner;
    }
    return std::unexpected(vfs_error::not_found);
}

std::string variant(std::string_view path, u32 bits) {
    std::string out = (bits & 4u) ? "./" + std::string(path) : std::string(path);
    if (bits & 1u)
        for (char& c : out) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    if (bits & 2u) std::ranges::replace(out, '/', '\\');
    if (bits & 8u) out += ";1";
    return out;
}

vfs::mount_id add_random_mount(vfs& table, ref_model& model, usize index, Random& random) {
    ref_mount spec{0, static_cast<i32>(random.range(0u, 3u)), {}};
    std::vector<named_bytes> files;
    auto add = [&](std::string path, u64 low) {
        std::vector<std::byte> bytes(static_cast<usize>(random.range(low, low + 7u)));
        for (auto& b : bytes) b = static_cast<std::byte>(random.next_u32() & 0xFFu);
        files.push_back({variant(path, random.next_u32()), bytes});
        spec.files.push_back({std::move(path), std::move(bytes)});
    };
    add(std::string("u") + static_cast<char>('0' + static_cast<int>(index)), 1u);
    constexpr std::string_view shared[] = {"a", "b/c", "b/d", "e/f/g"};
    for (const auto path : shared)
        if (random.range(0u, 1u) != 0) add(std::string(path), 0u);
    auto made = make_memory_mount(std::move(files));
    properties::check(made.has_value(), "generated mount names are valid");
    const auto id = table.add(std::move(*made), spec.priority);
    spec.id = id;
    const auto pos = std::ranges::find_if(model, [&](const ref_mount& m) { return m.priority < spec.priority; });
    model.insert(pos, std::move(spec));
    return id;
}

void check_table(const vfs& table, const ref_model& model, Random& random) {
    constexpr std::string_view paths[] = {"u0", "u1", "u2", "u3", "a", "b/c", "b/d", "e/f/g", "z"};
    for (const auto name : paths) {
        const auto q = variant(name, random.next_u32());
        const auto norm = normalize_path(q);
        properties::check(norm && *norm == name, "file path normalizes to its key");
        const auto want = resolve_ref(model, name);
        const auto got = table.resolve(q);
        const bool same = want ? got && got->mount == want->first && !got->info.directory &&
                                     got->info.size == want->second->bytes.size()
                               : !got && got.error() == want.error();
        properties::check(same, "resolve matches reference");
    }
    const auto& file = model[0].files.front();
    const auto size = static_cast<u64>(file.bytes.size());
    const auto offset = random.range(0u, size);
    std::array<std::byte, 8> out{};
    const auto read = table.read_range(variant(file.path, random.next_u32()), offset, std::span(out));
    const auto n = static_cast<usize>(std::min<u64>(8u, size - offset));
    properties::check(
        read && *read == n &&
            std::ranges::equal(std::span(out).first(n), std::span(file.bytes).subspan(static_cast<usize>(offset), n)),
        "read_range copies winning bytes");
    std::map<std::string, std::vector<u64>> holders;
    for (const auto& m : model)
        for (const auto& f : m.files) holders[f.path].push_back(m.id);
    std::vector<vfs::overlap> expected;
    for (const auto& [path, ids] : holders) {
        const auto found = resolve_ref(model, path);
        std::expected<vfs::mount_id, vfs_error> winner = std::unexpected(vfs_error::not_found);
        if (found)
            winner = found->first;
        else
            winner = std::unexpected(found.error());
        if (ids.size() > 1 || winner != ids.front()) expected.push_back({path, ids, winner});
    }
    const auto overlaps = table.overlaps();
    properties::check(overlaps && *overlaps == expected, "overlaps match reference");
}
} // namespace

void properties::check_vfs(Random& random) {
    vfs table;
    ref_model model;
    for (usize i = 0; i < 3; ++i) add_random_mount(table, model, i, random);
    check_table(table, model, random);
    const auto victim = model.front();
    const auto expected = victim.files.front().bytes;
    const auto selected = table.select_file(variant(victim.files.front().path, random.next_u32()));
    properties::check(selected.has_value() && selected->size() == expected.size(), "anchor selects its file");
    auto source = selected->open();
    properties::check(source.has_value(), "selected anchor opens");
    const vfs snapshot = table;
    properties::check(table.remove(victim.id), "live mount removes");
    std::erase_if(model, [&](const ref_mount& m) { return m.id == victim.id; });
    add_random_mount(table, model, 3, random);
    check_table(table, model, random);
    const auto kept = snapshot.resolve(victim.files.front().path);
    properties::check(kept && kept->mount == victim.id, "snapshot keeps removed mount");
    auto same = [&](const byte_source& s) {
        std::array<std::byte, 8> got{};
        return read_exact(s, 0, std::as_writable_bytes(std::span(got).first(expected.size()))).has_value() &&
               std::ranges::equal(std::span(got).first(expected.size()), expected);
    };
    properties::check(same(**source), "open source outlives removal");
    auto reopened = selected->open();
    properties::check(reopened && same(**reopened), "selected lease keeps original bytes");
}
