#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <charconv>
#include <limits>
#include <modding/pack_planner.hpp>
#include <queue>
#include <set>
#include <toml++/toml.hpp>
#include <utility>
#include <yyjson.h>

namespace modding {

using namespace core;

namespace {

constexpr usize kSha256HexLen = 64u;
constexpr StrView kSha256Prefix = "sha256:";
constexpr usize kMaxCookManifestBytes = usize{64} * kBytesPerMiB;

[[nodiscard]] bool IsLowerHex64(StrView s) noexcept {
    if (s.size() != kSha256HexLen) return false;
    return std::ranges::all_of(s, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

[[nodiscard]] Expected<u32, Str> ParseU32(StrView part) {
    if (part.empty()) return std::unexpected(Str{"empty version component"});
    u32 val = 0;
    const auto* begin = part.data();
    const auto* end = begin + part.size();
    const auto [ptr, ec] = std::from_chars(begin, end, val);
    if (ec != std::errc{} || ptr != end) return std::unexpected(Str{"invalid integer in semver"});
    return val;
}

[[nodiscard]] Expected<SemVerConstraint, Str> ParseSingleConstraint(StrView tok) {
    tok = TrimAscii(tok);
    if (tok.empty()) return std::unexpected(Str{"empty semver constraint"});
    SemVerOp op = SemVerOp::Ge;
    if (tok.starts_with(">=")) {
        op = SemVerOp::Ge;
        tok.remove_prefix(2);
    } else if (tok.starts_with("<=")) {
        op = SemVerOp::Le;
        tok.remove_prefix(2);
    } else if (tok.starts_with(">")) {
        op = SemVerOp::Gt;
        tok.remove_prefix(1);
    } else if (tok.starts_with("<")) {
        op = SemVerOp::Lt;
        tok.remove_prefix(1);
    } else if (tok.starts_with("=")) {
        op = SemVerOp::Exact;
        tok.remove_prefix(1);
    } else if (tok.starts_with("^")) {
        op = SemVerOp::Caret;
        tok.remove_prefix(1);
    } else if (tok.starts_with("~")) {
        op = SemVerOp::Tilde;
        tok.remove_prefix(1);
    }
    auto ver = ParseSemVer(TrimAscii(tok));
    if (!ver) return std::unexpected(std::move(ver.error()));
    return SemVerConstraint{op, *ver};
}

[[nodiscard]] Expected<PackKind, Str> ParsePackKind(StrView raw) {
    if (raw == "base") return PackKind::Base;
    if (raw == "dlc") return PackKind::Dlc;
    if (raw == "mod") return PackKind::Mod;
    if (raw == "total_conversion") return PackKind::TotalConversion;
    return std::unexpected(Str{"unknown pack kind: "} + Str(raw));
}

[[nodiscard]] bool ShouldExcludeFromDigest(StrView rel_path) noexcept {
    if (rel_path == "pack.toml") return true;
    if (rel_path.ends_with(".bak")) return true;
    return rel_path.starts_with(".git/") || rel_path.contains("/.git/");
}

void CollectMountFiles(const io::Mount& mount, StrView dir, std::vector<Str>& out) {
    auto entries = mount.List(dir);
    if (!entries) return;
    for (const auto& entry : *entries) {
        const Str full = dir.empty() ? entry.name : (Str(dir) + "/" + entry.name);
        if (entry.directory) {
            CollectMountFiles(mount, full, out);
        } else if (!ShouldExcludeFromDigest(full)) {
            out.push_back(full);
        }
    }
}

[[nodiscard]] Expected<void, Str> VerifyOneCookEntry(const io::Mount& mount, StrView path, StrView expected_hex) {
    if (!IsLowerHex64(expected_hex)) {
        return std::unexpected(Str{"invalid sha256 hex for cook entry '"} + Str(path) + "'");
    }
    auto bytes = io::ReadText(mount, path, kMaxCookManifestBytes);
    if (!bytes) {
        return std::unexpected(Str{"cook_manifest.json entry missing or unreadable: '"} + Str(path) + "'");
    }
    const Str actual = core::Sha256Hex(StrView{*bytes});
    if (actual != expected_hex) {
        return std::unexpected(Str{"SHA-256 mismatch for '"} + Str(path) + "'");
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseStringArray(const toml::table& tbl, StrView key, std::vector<Str>& out) {
    const auto* node = tbl.get(key);
    if (node == nullptr) return {};
    const auto* arr = node->as_array();
    if (arr == nullptr) return std::unexpected(Str{"'"} + Str(key) + "' must be an array of strings");
    for (const auto& elem : *arr) {
        const auto* sv = elem.as_string();
        if (sv == nullptr) return std::unexpected(Str{"'"} + Str(key) + "' elements must be strings");
        out.push_back(sv->get());
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseDependenciesNode(const toml::table& root, const toml::table& section,
                                                        std::vector<PackDependency>& out) {
    if (const auto* deps_arr = section.get("dependencies")) {
        if (const auto* arr = deps_arr->as_array()) {
            for (const auto& elem : *arr) {
                const auto* sv = elem.as_string();
                if (sv == nullptr) return std::unexpected(Str{"dependencies array elements must be strings"});
                auto dep = PackPlanner::ParseDependencySpec(sv->get());
                if (!dep) return std::unexpected(std::move(dep.error()));
                out.push_back(std::move(*dep));
            }
        }
    }
    if (const auto* deps_tbl = root.get_as<toml::table>("dependencies")) {
        for (const auto& [k, v] : *deps_tbl) {
            const auto* sv = v.as_string();
            if (sv == nullptr) return std::unexpected(Str{"[dependencies] values must be version range strings"});
            const Str combined = Str(k.str()) + " " + sv->get();
            auto dep = PackPlanner::ParseDependencySpec(combined);
            if (!dep) return std::unexpected(std::move(dep.error()));
            out.push_back(std::move(*dep));
        }
    }
    return {};
}

struct GraphNode {
    usize pack_idx = 0;
    u32 in_degree = 0;
    u32 level = 0;
    std::vector<usize> dependents;
};

[[nodiscard]] Opt<PackProblem> ValidateManifests(Span<const PackManifest> active, SemVer sdk_ver,
                                                 ankerl::unordered_dense::map<Str, usize>& by_id) {
    for (usize i = 0; i < active.size(); ++i) {
        const auto& p = active[i];
        if (p.id.empty()) {
            return PackProblem{PackProblemKind::InvalidManifest, {}, {}, "pack id must not be empty"};
        }
        if (p.sdk_api_version.major != sdk_ver.major || p.sdk_api_version.minor > sdk_ver.minor) {
            return PackProblem{PackProblemKind::IncompatibleSdkApi, p.id, {}, "pack requires incompatible sdk api"};
        }
        if (!by_id.emplace(p.id, i).second) {
            return PackProblem{PackProblemKind::DuplicateID, p.id, {}, "duplicate pack id '" + p.id + "'"};
        }
    }
    return std::nullopt;
}

[[nodiscard]] Opt<PackProblem> AddDependencyEdges(Span<const PackManifest> active,
                                                  const ankerl::unordered_dense::map<Str, usize>& by_id,
                                                  std::vector<GraphNode>& graph) {
    for (usize i = 0; i < active.size(); ++i) {
        const auto& pack = active[i];
        for (const Str& conflict_id : pack.conflicts) {
            if (by_id.contains(conflict_id)) {
                return PackProblem{PackProblemKind::Conflict, pack.id, conflict_id,
                                   "pack '" + pack.id + "' conflicts with '" + conflict_id + "'"};
            }
        }
        for (const PackDependency& dep : pack.dependencies) {
            const auto it = by_id.find(dep.id);
            if (dep.kind == DependencyKind::Incompatible) {
                if (it != by_id.end() && (dep.range.Empty() || dep.range.Satisfies(active[it->second].version))) {
                    return PackProblem{PackProblemKind::Conflict, pack.id, dep.id,
                                       "pack '" + pack.id + "' is incompatible with '" + dep.id + "'"};
                }
                continue;
            }
            if (it == by_id.end()) {
                if (dep.kind == DependencyKind::Required) {
                    return PackProblem{PackProblemKind::MissingDependency, pack.id, dep.id,
                                       "pack '" + pack.id + "' missing dependency '" + dep.id + "'"};
                }
                continue;
            }
            if (!dep.range.Satisfies(active[it->second].version)) {
                return PackProblem{PackProblemKind::VersionMismatch, pack.id, dep.id,
                                   "pack '" + pack.id + "' version constraint failed for '" + dep.id + "'"};
            }
            graph[it->second].dependents.push_back(i);
            ++graph[i].in_degree;
        }
        for (const Str& after_id : pack.load_after) {
            if (const auto it = by_id.find(after_id); it != by_id.end()) {
                graph[it->second].dependents.push_back(i);
                ++graph[i].in_degree;
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool SatisfiesCaret(SemVer version, SemVer c) noexcept {
    if (c < version) return false;
    if (version.major > 0) return c.major == version.major;
    if (version.minor > 0) return c.major == 0 && c.minor == version.minor;
    return c.major == 0 && c.minor == 0 && c.patch == version.patch;
}

[[nodiscard]] Expected<void, Str> ParseManifestScalars(const toml::table& sec, PackManifest& m) {
    if (const auto* fv_node = sec.get("format_version")) {
        const auto fv = fv_node->value<i64>();
        if (!fv || *fv != 1) {
            return std::unexpected(Str{"unsupported pack 'format_version'; expected 1"});
        }
        m.format_version = 1u;
    }
    const auto id = sec["id"].value<Str>();
    if (!id || id->empty()) return std::unexpected(Str{"pack manifest requires non-empty 'id'"});
    m.id = *id;

    if (const auto ver_str = sec["version"].value<Str>()) {
        auto v = ParseSemVer(*ver_str);
        if (!v) return std::unexpected(std::move(v.error()));
        m.version = *v;
    }
    const auto sdk_str = sec["sdk_api_version"].value<Str>().or_else([&] { return sec["requires_sdk"].value<Str>(); });
    if (sdk_str) {
        auto v = ParseSemVer(*sdk_str);
        if (!v) return std::unexpected(std::move(v.error()));
        m.sdk_api_version = *v;
    }
    const auto kind_str = sec["kind"].value<Str>().or_else([&] { return sec["type"].value<Str>(); });
    if (kind_str) {
        auto k = ParsePackKind(*kind_str);
        if (!k) return std::unexpected(std::move(k.error()));
        m.kind = *k;
    }
    if (const auto digest = sec["content_digest"].value<Str>()) {
        if (!digest->starts_with(kSha256Prefix) || !IsLowerHex64(StrView{*digest}.substr(kSha256Prefix.size()))) {
            return std::unexpected(Str{"invalid content_digest format"});
        }
        m.content_digest = *digest;
    }
    return {};
}

[[nodiscard]] Expected<void, Str> VerifyCookEntriesObject(const io::Mount& mount, yyjson_val* obj) {
    usize idx = 0;
    usize max = 0;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(obj, idx, max, key, val) {
        StrView sha;
        if (yyjson_is_str(val)) {
            sha = StrView{yyjson_get_str(val), yyjson_get_len(val)};
        } else if (yyjson_is_obj(val)) {
            yyjson_val* sha_val = yyjson_obj_get(val, "sha256");
            if (sha_val == nullptr || !yyjson_is_str(sha_val)) continue;
            sha = StrView{yyjson_get_str(sha_val), yyjson_get_len(sha_val)};
        } else {
            return std::unexpected(Str{"invalid cook_manifest.json entry"});
        }
        const StrView path{yyjson_get_str(key), yyjson_get_len(key)};
        if (auto ok = VerifyOneCookEntry(mount, path, sha); !ok) return ok;
    }
    return {};
}

[[nodiscard]] Expected<void, Str> VerifyCookEntriesArray(const io::Mount& mount, yyjson_val* arr) {
    usize idx = 0;
    usize max = 0;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(arr, idx, max, item) {
        if (!yyjson_is_obj(item)) return std::unexpected(Str{"invalid cook_manifest.json entry"});
        yyjson_val* path_val = yyjson_obj_get(item, "path");
        yyjson_val* sha_val = yyjson_obj_get(item, "sha256");
        if (path_val == nullptr || !yyjson_is_str(path_val) || sha_val == nullptr || !yyjson_is_str(sha_val)) {
            return std::unexpected(Str{"cook_manifest.json array entry requires path and sha256"});
        }
        const StrView path{yyjson_get_str(path_val), yyjson_get_len(path_val)};
        const StrView sha{yyjson_get_str(sha_val), yyjson_get_len(sha_val)};
        if (auto ok = VerifyOneCookEntry(mount, path, sha); !ok) return ok;
    }
    return {};
}

[[nodiscard]] Expected<PackPlan, PackProblem> RunTopoSort(Span<const PackManifest> active,
                                                          std::vector<GraphNode>& graph, const std::set<Str>& dropped) {
    auto cmp = [&](usize a, usize b) {
        if (graph[a].level != graph[b].level) return graph[a].level > graph[b].level;
        if (active[a].kind != active[b].kind) return static_cast<u8>(active[a].kind) > static_cast<u8>(active[b].kind);
        return active[a].id > active[b].id;
    };
    std::priority_queue<usize, std::vector<usize>, decltype(cmp)> ready(cmp);
    for (usize i = 0; i < graph.size(); ++i) {
        if (graph[i].in_degree == 0) ready.push(i);
    }

    PackPlan plan{};
    plan.order.reserve(active.size());
    while (!ready.empty()) {
        const usize u = ready.top();
        ready.pop();
        plan.order.push_back(PlannedPack{active[u].id, active[u].kind, graph[u].level});
        for (const usize v : graph[u].dependents) {
            graph[v].level = std::max(graph[v].level, graph[u].level + 1u);
            if (--graph[v].in_degree == 0) ready.push(v);
        }
    }

    if (plan.order.size() != active.size()) {
        for (usize i = 0; i < graph.size(); ++i) {
            if (graph[i].in_degree > 0) {
                return std::unexpected(PackProblem{
                    PackProblemKind::Cycle, active[i].id, {}, "dependency cycle involving '" + active[i].id + "'"});
            }
        }
    }
    plan.replaced_ids.assign(dropped.begin(), dropped.end());
    return plan;
}

} // namespace

bool SemVerConstraint::Satisfies(SemVer c) const noexcept {
    switch (op) {
    case SemVerOp::Exact:
        return c == version;
    case SemVerOp::Ge:
        return c >= version;
    case SemVerOp::Gt:
        return c > version;
    case SemVerOp::Le:
        return c <= version;
    case SemVerOp::Lt:
        return c < version;
    case SemVerOp::Caret:
        return SatisfiesCaret(version, c);
    case SemVerOp::Tilde:
        return c >= version && c.major == version.major && c.minor == version.minor;
    }
    return false;
}

bool SemVerRange::Satisfies(SemVer candidate) const noexcept {
    return std::ranges::all_of(constraints, [&](const SemVerConstraint& c) { return c.Satisfies(candidate); });
}

Expected<SemVer, Str> ParseSemVer(StrView text) {
    text = TrimAscii(text);
    const usize d1 = text.find('.');
    if (d1 == StrView::npos) return std::unexpected(Str{"semver requires major.minor[.patch]"});
    const usize d2 = text.find('.', d1 + 1);
    if (d2 != StrView::npos && text.find('.', d2 + 1) != StrView::npos) {
        return std::unexpected(Str{"semver requires major.minor[.patch]"});
    }
    auto maj = ParseU32(text.substr(0, d1));
    if (!maj) return std::unexpected(std::move(maj.error()));
    if (d2 == StrView::npos) {
        auto min = ParseU32(text.substr(d1 + 1));
        if (!min) return std::unexpected(std::move(min.error()));
        return SemVer{*maj, *min, 0u};
    }
    auto min = ParseU32(text.substr(d1 + 1, d2 - d1 - 1));
    if (!min) return std::unexpected(std::move(min.error()));
    auto pat = ParseU32(text.substr(d2 + 1));
    if (!pat) return std::unexpected(std::move(pat.error()));
    return SemVer{*maj, *min, *pat};
}

Str FormatSemVer(SemVer ver) {
    return std::to_string(ver.major) + "." + std::to_string(ver.minor) + "." + std::to_string(ver.patch);
}

Expected<SemVerRange, Str> ParseSemVerRange(StrView text) {
    text = TrimAscii(text);
    SemVerRange range{};
    if (text.empty() || text == "*") return range;
    usize pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == ',' || text[pos] == '\t')) ++pos;
        if (pos >= text.size()) break;
        const usize start = pos;
        while (pos < text.size() && text[pos] != ' ' && text[pos] != ',' && text[pos] != '\t') ++pos;
        auto c = ParseSingleConstraint(text.substr(start, pos - start));
        if (!c) return std::unexpected(std::move(c.error()));
        range.constraints.push_back(*c);
    }
    return range;
}

Expected<PackDependency, Str> PackPlanner::ParseDependencySpec(StrView spec) {
    spec = TrimAscii(spec);
    if (spec.empty()) return std::unexpected(Str{"empty dependency spec"});
    PackDependency dep{};
    if (spec.front() == '?') {
        dep.kind = DependencyKind::Optional;
        spec = TrimAscii(spec.substr(1));
    } else if (spec.front() == '!') {
        dep.kind = DependencyKind::Incompatible;
        spec = TrimAscii(spec.substr(1));
    }
    const usize sp = spec.find_first_of(" \t");
    if (sp == StrView::npos) {
        dep.id = Str(spec);
        if (dep.id.empty()) return std::unexpected(Str{"missing dependency id"});
        return dep;
    }
    dep.id = Str(spec.substr(0, sp));
    auto range = ParseSemVerRange(spec.substr(sp + 1));
    if (!range) return std::unexpected(std::move(range.error()));
    dep.range = std::move(*range);
    return dep;
}

Expected<PackManifest, Str> PackPlanner::ParseManifestToml(StrView toml_text) {
    toml::table root;
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& e) {
        return std::unexpected(Str{"pack manifest TOML parse error: "} + Str(e.description()));
    }
    const toml::table* sec = root.get_as<toml::table>("pack");
    if (sec == nullptr) sec = root.get_as<toml::table>("mod");
    if (sec == nullptr) sec = &root;

    PackManifest m{};
    if (auto r = ParseManifestScalars(*sec, m); !r) return std::unexpected(std::move(r.error()));
    if (auto r = ParseStringArray(*sec, "load_after", m.load_after); !r) return std::unexpected(std::move(r.error()));
    if (auto r = ParseStringArray(*sec, "conflicts", m.conflicts); !r) return std::unexpected(std::move(r.error()));
    if (auto r = ParseStringArray(*sec, "replaces", m.replaces); !r) return std::unexpected(std::move(r.error()));
    if (auto r = ParseStringArray(*sec, "capabilities", m.capabilities); !r)
        return std::unexpected(std::move(r.error()));
    if (auto r = ParseDependenciesNode(root, *sec, m.dependencies); !r) return std::unexpected(std::move(r.error()));
    return m;
}

Expected<PackPlan, PackProblem> PackPlanner::Resolve(Span<const PackManifest> packs, SemVer current_sdk_version) {
    std::set<Str> replaced;
    for (const auto& p : packs) {
        for (const Str& r : p.replaces) replaced.insert(r);
    }

    std::vector<PackManifest> active;
    std::set<Str> dropped;
    for (const auto& p : packs) {
        if (replaced.contains(p.id)) {
            dropped.insert(p.id);
        } else {
            active.push_back(p);
        }
    }

    ankerl::unordered_dense::map<Str, usize> by_id;
    if (auto err = ValidateManifests(active, current_sdk_version, by_id)) return std::unexpected(std::move(*err));

    std::vector<GraphNode> graph(active.size());
    for (usize i = 0; i < active.size(); ++i) graph[i].pack_idx = i;
    if (auto err = AddDependencyEdges(active, by_id, graph)) return std::unexpected(std::move(*err));
    return RunTopoSort(active, graph, dropped);
}

Expected<Str, Str> PackPlanner::ComputeContentDigest(const io::Mount& mount) {
    std::vector<Str> files;
    CollectMountFiles(mount, {}, files);
    std::ranges::sort(files);

    core::SHA256Hasher hasher;
    const byte nul{0};
    for (const Str& path : files) {
        auto bytes = io::ReadText(mount, path, kMaxCookManifestBytes);
        if (!bytes) return std::unexpected(Str{"failed reading file for digest: '"} + path + "'");
        hasher.Update(StrView{path});
        hasher.Update(ByteSpan{&nul, 1});
        const Str len_str = std::to_string(bytes->size());
        hasher.Update(StrView{len_str});
        hasher.Update(ByteSpan{&nul, 1});
        hasher.Update(StrView{*bytes});
        hasher.Update(ByteSpan{&nul, 1});
    }
    return Str(kSha256Prefix) + hasher.FinalizeHex();
}

Expected<void, Str> PackPlanner::VerifyContentDigest(const io::Mount& mount, StrView expected_digest) {
    if (!expected_digest.starts_with(kSha256Prefix) || !IsLowerHex64(expected_digest.substr(kSha256Prefix.size()))) {
        return std::unexpected(Str{"malformed expected content_digest"});
    }
    auto computed = ComputeContentDigest(mount);
    if (!computed) return std::unexpected(std::move(computed.error()));
    if (*computed != expected_digest) {
        return std::unexpected(Str{"content_digest mismatch: expected "} + Str(expected_digest) + ", computed " +
                               *computed);
    }
    return {};
}

Expected<void, Str> PackPlanner::VerifyCookManifest(const io::Mount& mount, StrView cook_manifest_json) {
    if (cook_manifest_json.empty() || cook_manifest_json.size() > kMaxCookManifestBytes) {
        return std::unexpected(Str{"cook_manifest.json empty or oversized"});
    }
    yyjson_read_err err{};
    auto doc =
        core::raii::MakeUniqueResource(yyjson_read_opts(const_cast<char*>(cook_manifest_json.data()),
                                                        cook_manifest_json.size(), YYJSON_READ_NOFLAG, nullptr, &err),
                                       [](yyjson_doc* d) noexcept { yyjson_doc_free(d); });
    if (!doc) {
        return std::unexpected(Str{"invalid cook_manifest.json"});
    }
    yyjson_val* root = yyjson_doc_get_root(doc.Get());
    if (root == nullptr || !yyjson_is_obj(root)) {
        return std::unexpected(Str{"invalid cook_manifest.json"});
    }
    yyjson_val* fv = yyjson_obj_get(root, "format_version");
    const bool valid_v1 = (fv != nullptr) && ((yyjson_is_uint(fv) && yyjson_get_uint(fv) == 1u) ||
                                              (yyjson_is_sint(fv) && yyjson_get_sint(fv) == 1));
    if (!valid_v1) {
        return std::unexpected(Str{"cook_manifest.json requires format_version = 1"});
    }
    yyjson_val* entries = yyjson_obj_get(root, "entries");
    if (entries == nullptr) return {};
    if (yyjson_is_obj(entries)) {
        return VerifyCookEntriesObject(mount, entries);
    }
    if (yyjson_is_arr(entries)) {
        return VerifyCookEntriesArray(mount, entries);
    }
    return std::unexpected(Str{"cook_manifest.json entries must be object or array"});
}

Expected<std::vector<MountedPackInfo>, PackProblem> PackPlanner::MountResolved(io::AsyncVFS& vfs,
                                                                               Span<const PackMountInput> inputs,
                                                                               SemVer current_sdk_version,
                                                                               bool verify_digests) {
    constexpr i32 kMountPriorityStep = 10;
    std::vector<PackManifest> manifests;
    manifests.reserve(inputs.size());
    ankerl::unordered_dense::map<Str, usize> input_idx;
    for (usize i = 0; i < inputs.size(); ++i) {
        manifests.push_back(inputs[i].manifest);
        input_idx.insert_or_assign(inputs[i].manifest.id, i);
    }

    auto plan = Resolve(manifests, current_sdk_version);
    if (!plan) return std::unexpected(std::move(plan.error()));

    std::vector<MountedPackInfo> mounted;
    mounted.reserve(plan->order.size());
    i32 priority = kMountPriorityStep;
    for (const auto& entry : plan->order) {
        const auto& input = inputs[input_idx.at(entry.id)];
        if (verify_digests && input.mount) {
            if (!input.manifest.content_digest.empty()) {
                if (auto ok = VerifyContentDigest(*input.mount, input.manifest.content_digest); !ok) {
                    return std::unexpected(
                        PackProblem{PackProblemKind::DigestMismatch, entry.id, {}, std::move(ok.error())});
                }
            }
            if (auto cook = io::ReadText(*input.mount, "cook_manifest.json", kMaxCookManifestBytes)) {
                if (auto ok = VerifyCookManifest(*input.mount, *cook); !ok) {
                    return std::unexpected(
                        PackProblem{PackProblemKind::DigestMismatch, entry.id, {}, std::move(ok.error())});
                }
            }
        }
        io::Vfs::mount_id mid{};
        if (input.mount) {
            mid = vfs.AddMount(input.mount, priority, entry.id);
        }
        mounted.push_back(MountedPackInfo{input.manifest, input.mount, mid, priority});
        priority += kMountPriorityStep;
    }
    return mounted;
}

Opt<Str> PackPlanner::FindPackScript(const io::Mount& mount, StrView stage_stem, usize max_bytes) {
    const Str nested = "scripts/" + Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, nested, max_bytes)) return std::move(*s);
    const Str root = Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, root, max_bytes)) return std::move(*s);
    return std::nullopt;
}

} // namespace modding
