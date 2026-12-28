#include <engine/core/checked.hpp>
#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/modding/pack_planner.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <charconv>
#include <set>
#include <toml++/toml.hpp>
#include <utility>
#include <yyjson.h>

namespace modding {

using namespace core;

namespace internal {

constexpr usize kSha256HexLen = 64u;
constexpr StrView kSha256Prefix = "sha256:";
constexpr usize kMaxManifestBytes = usize{16u} * kBytesPerMiB;
constexpr usize kMaxCookManifestBytes = usize{64u} * kBytesPerMiB;

[[nodiscard]] constexpr u8 PackKindRank(PackKind kind) noexcept {
    switch (kind) {
    case PackKind::TotalConversion:
    case PackKind::Base:
        return 0u;
    case PackKind::Dlc:
        return 1u;
    case PackKind::Mod:
        return 2u;
    }
    return 2u;
}

[[nodiscard]] bool IsLowerHex64(StrView s) noexcept {
    if (s.size() != kSha256HexLen) return false;
    return std::ranges::all_of(s, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

[[nodiscard]] Expected<u32, Str> ParseU32(StrView part) {
    if (part.empty()) return std::unexpected(Str{"empty version component"});
    u32 val = 0u;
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
        tok.remove_prefix(2u);
    } else if (tok.starts_with("<=")) {
        op = SemVerOp::Le;
        tok.remove_prefix(2u);
    } else if (tok.starts_with(">")) {
        op = SemVerOp::Gt;
        tok.remove_prefix(1u);
    } else if (tok.starts_with("<")) {
        op = SemVerOp::Lt;
        tok.remove_prefix(1u);
    } else if (tok.starts_with("=")) {
        op = SemVerOp::Exact;
        tok.remove_prefix(1u);
    } else if (tok.starts_with("^")) {
        op = SemVerOp::Caret;
        tok.remove_prefix(1u);
    } else if (tok.starts_with("~")) {
        op = SemVerOp::Tilde;
        tok.remove_prefix(1u);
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

[[nodiscard]] Expected<u32, Str> ParseResetScopeNames(const std::vector<Str>& names) {
    u32 mask = 0u;
    for (const Str& name : names) {
        if (name == "catalogs") {
            mask |= ResetScopeBit(ResetScope::Catalogs);
        } else if (name == "scripts") {
            mask |= ResetScopeBit(ResetScope::Scripts);
        } else if (name == "overlays") {
            mask |= ResetScopeBit(ResetScope::Overlays);
        } else if (name == "caches") {
            mask |= ResetScopeBit(ResetScope::Caches);
        } else if (name == "locales") {
            mask |= ResetScopeBit(ResetScope::Locales);
        } else if (name == "all") {
            mask |= ResetScopeBit(ResetScope::All);
        } else {
            return std::unexpected(Str{"unknown total_conversion reset scope '"} + name + "'");
        }
    }
    return mask;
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

[[nodiscard]] bool SatisfiesCaret(SemVer version, SemVer c) noexcept {
    if (c < version) return false;
    if (version.major > 0u) return c.major == version.major;
    if (version.minor > 0u) return c.major == 0u && c.minor == version.minor;
    return c.major == 0u && c.minor == 0u && c.patch == version.patch;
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
    usize idx = 0u;
    usize max = 0u;
    yyjson_val* key = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(obj, idx, max, key, val) {
        StrView sha;
        if (yyjson_is_str(val)) {
            sha = StrView{yyjson_get_str(val), yyjson_get_len(val)};
        } else if (yyjson_is_obj(val)) {
            yyjson_val* sha_val = yyjson_obj_get(val, "sha256");
            if (sha_val == nullptr) continue;
            if (!yyjson_is_str(sha_val)) return std::unexpected(Str{"invalid cook_manifest.json entry sha256"});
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
    usize idx = 0u;
    usize max = 0u;
    yyjson_val* item = nullptr;
    yyjson_arr_foreach(arr, idx, max, item) {
        if (!yyjson_is_obj(item)) return std::unexpected(Str{"invalid cook_manifest.json entry"});
        yyjson_val* path_val = yyjson_obj_get(item, "path");
        yyjson_val* sha_val = yyjson_obj_get(item, "sha256");
        if (path_val == nullptr || !yyjson_is_str(path_val)) {
            return std::unexpected(Str{"cook_manifest.json array entry requires string path"});
        }
        if (sha_val == nullptr) continue;
        if (!yyjson_is_str(sha_val)) {
            return std::unexpected(Str{"cook_manifest.json array entry sha256 must be string"});
        }
        const StrView path{yyjson_get_str(path_val), yyjson_get_len(path_val)};
        const StrView sha{yyjson_get_str(sha_val), yyjson_get_len(sha_val)};
        if (auto ok = VerifyOneCookEntry(mount, path, sha); !ok) return ok;
    }
    return {};
}

[[nodiscard]] PackProblemKind MapIoProblemKind(io::PackageProblem::Kind kind) noexcept {
    switch (kind) {
    case io::PackageProblem::Kind::DuplicateId:
        return PackProblemKind::DuplicateID;
    case io::PackageProblem::Kind::MissingDependency:
        return PackProblemKind::MissingDependency;
    case io::PackageProblem::Kind::VersionTooOld:
        return PackProblemKind::VersionMismatch;
    case io::PackageProblem::Kind::Conflict:
        return PackProblemKind::Conflict;
    case io::PackageProblem::Kind::Cycle:
        return PackProblemKind::Cycle;
    }
    return PackProblemKind::Conflict;
}

[[nodiscard]] Str FormatIoProblemDetail(const io::PackageProblem& prob) {
    switch (prob.what) {
    case io::PackageProblem::Kind::DuplicateId:
        return "duplicate pack id '" + prob.package + "'";
    case io::PackageProblem::Kind::MissingDependency:
        return "pack '" + prob.package + "' missing dependency '" + prob.other + "'";
    case io::PackageProblem::Kind::VersionTooOld:
        return "pack '" + prob.package + "' version constraint failed for '" + prob.other + "'";
    case io::PackageProblem::Kind::Conflict:
        return "pack '" + prob.package + "' conflicts with '" + prob.other + "'";
    case io::PackageProblem::Kind::Cycle:
        return "dependency cycle involving '" + prob.package + "'";
    }
    return "pack resolution error";
}

[[nodiscard]] Opt<PackProblem> CollectActiveAndCheckTc(Span<const PackManifest> packs, SemVer sdk_ver,
                                                       std::vector<usize>& out_active,
                                                       ankerl::unordered_dense::map<Str, usize>& out_by_id,
                                                       Str& out_tc_id) {
    std::set<StrView> replaced;
    for (const PackManifest& p : packs) {
        for (const Str& rep : p.replaces) {
            if (!rep.empty() && rep != p.id) replaced.insert(rep);
        }
    }
    for (const PackManifest& p : packs) {
        if (replaced.contains(p.id)) continue;
        if (p.id.empty()) {
            return PackProblem{PackProblemKind::InvalidManifest, {}, {}, "pack id must not be empty"};
        }
        if (p.kind == PackKind::TotalConversion) {
            if (!out_tc_id.empty()) {
                return PackProblem{PackProblemKind::Conflict, p.id, out_tc_id,
                                   "at most one total_conversion pack may be active at a time"};
            }
            out_tc_id = p.id;
        }
    }
    if (!out_tc_id.empty()) {
        for (const PackManifest& p : packs) {
            if (p.kind == PackKind::Base && p.id != out_tc_id) replaced.insert(p.id);
        }
    }

    for (usize i = 0u; i < packs.size(); ++i) {
        const PackManifest& p = packs[i];
        if (replaced.contains(p.id)) continue;
        if (p.sdk_api_version.major != sdk_ver.major || p.sdk_api_version.minor > sdk_ver.minor) {
            return PackProblem{PackProblemKind::IncompatibleSdkApi, p.id, {}, "pack requires incompatible sdk api"};
        }
        if (!out_by_id.emplace(p.id, i).second) {
            return PackProblem{PackProblemKind::DuplicateID, p.id, {}, "duplicate pack id '" + p.id + "'"};
        }
        out_active.push_back(i);
    }
    return std::nullopt;
}

[[nodiscard]] Opt<PackProblem> ValidateSemVerConstraints(Span<const PackManifest> packs,
                                                         const std::vector<usize>& active,
                                                         const ankerl::unordered_dense::map<Str, usize>& by_id) {
    std::vector<usize> sorted_active = active;
    std::ranges::sort(sorted_active, [&](usize a, usize b) { return packs[a].id < packs[b].id; });

    for (const usize idx : sorted_active) {
        const PackManifest& p = packs[idx];
        for (const PackDependency& dep : p.dependencies) {
            const auto it = by_id.find(dep.id);
            if (dep.kind == DependencyKind::Incompatible) continue;
            if (it == by_id.end()) continue;
            if (!dep.range.Satisfies(packs[it->second].version)) {
                return PackProblem{PackProblemKind::VersionMismatch, p.id, dep.id,
                                   "pack '" + p.id + "' version constraint failed for '" + dep.id + "'"};
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::vector<io::Package> BuildIoPackages(Span<const PackManifest> packs,
                                                       const ankerl::unordered_dense::map<Str, usize>& by_id,
                                                       StrView active_tc_id) {
    std::vector<io::Package> io_pkgs;
    io_pkgs.reserve(packs.size());
    for (const PackManifest& p : packs) {
        io::Package pkg{};
        pkg.id = p.id;
        pkg.version = io::Version{p.version.major, p.version.minor, p.version.patch};
        pkg.after = p.load_after;
        pkg.conflicts = p.conflicts;
        pkg.replaces = p.replaces;
        pkg.tie_break_rank = PackKindRank(p.kind);
        if (!active_tc_id.empty() && p.id == active_tc_id) {
            for (const PackManifest& other : packs) {
                if (other.kind == PackKind::Base && other.id != active_tc_id) {
                    pkg.replaces.push_back(other.id);
                }
            }
        }
        for (const PackDependency& dep : p.dependencies) {
            if (dep.kind == DependencyKind::Required) {
                pkg.depends.push_back(io::Dependency{dep.id, io::Version{0u, 0u, 0u}});
            } else if (dep.kind == DependencyKind::Optional) {
                pkg.optional_depends.push_back(io::Dependency{dep.id, io::Version{0u, 0u, 0u}});
            } else if (dep.kind == DependencyKind::Incompatible) {
                const auto it = by_id.find(dep.id);
                if (it != by_id.end() && (dep.range.Empty() || dep.range.Satisfies(packs[it->second].version))) {
                    pkg.conflicts.push_back(dep.id);
                }
            }
        }
        io_pkgs.push_back(std::move(pkg));
    }
    return io_pkgs;
}

[[nodiscard]] Expected<PackManifest, PackProblem> ReadDeclaredPackManifest(const MountStageInput& input) {
    if (input.mount == nullptr) {
        return std::unexpected(
            PackProblem{PackProblemKind::InvalidManifest, input.source_label, {}, "mount provider is null"});
    }
    auto text = io::ReadText(*input.mount, "pack.toml", kMaxManifestBytes);
    if (!text && text.error() == io::VfsError::NotFound) {
        text = io::ReadText(*input.mount, "mod.toml", kMaxManifestBytes);
    }
    if (!text || text->empty()) {
        const Str reason = !text ? Str{io::VfsErrorName(text.error())} : Str{"empty manifest"};
        return std::unexpected(
            PackProblem{PackProblemKind::InvalidManifest,
                        input.source_label,
                        {},
                        "declared pack '" + input.source_label + "' missing valid pack.toml/mod.toml: " + reason});
    }
    auto parsed = PackPlanner::ParseManifestToml(*text);
    if (!parsed) {
        return std::unexpected(
            PackProblem{PackProblemKind::InvalidManifest,
                        input.source_label,
                        {},
                        "declared pack '" + input.source_label + "' manifest invalid: " + parsed.error()});
    }
    return std::move(*parsed);
}

[[nodiscard]] Expected<void, PackProblem> VerifyPackDigests(const PackManifest& manifest, const io::Mount& mount) {
    if (!manifest.content_digest.empty()) {
        if (auto ok = PackPlanner::VerifyContentDigest(mount, manifest.content_digest); !ok) {
            return std::unexpected(
                PackProblem{PackProblemKind::DigestMismatch, manifest.id, {}, std::move(ok.error())});
        }
    }
    auto cook = io::ReadText(mount, "cook_manifest.json", kMaxCookManifestBytes);
    if (cook) {
        if (auto ok = PackPlanner::VerifyCookManifest(mount, *cook); !ok) {
            return std::unexpected(
                PackProblem{PackProblemKind::DigestMismatch, manifest.id, {}, std::move(ok.error())});
        }
    } else if (cook.error() != io::VfsError::NotFound) {
        return std::unexpected(
            PackProblem{PackProblemKind::DigestMismatch,
                        manifest.id,
                        {},
                        Str{"failed to read cook_manifest.json: "} + Str{io::VfsErrorName(cook.error())}});
    }
    return {};
}

[[nodiscard]] std::vector<SemanticLayer> BuildSemanticLayers(const StagedMountStack& staged) {
    std::vector<SemanticLayer> layers;
    layers.reserve(staged.entries.size());
    for (const StagedMountEntry& entry : staged.entries) {
        SemanticLayer layer{};
        layer.pack_id = entry.id;
        layer.priority = entry.priority;
        layer.mount = entry.mount;
        layer.is_base_or_provider = entry.layer_kind == MountLayerKind::Provider ||
                                    (entry.manifest.has_value() && entry.manifest->kind == PackKind::Base);
        layer.is_total_conversion = entry.manifest.has_value() && entry.manifest->kind == PackKind::TotalConversion;
        if (entry.manifest.has_value()) {
            for (const Str& mask : entry.manifest->masks) {
                layer.masked_paths.emplace(mask);
            }
        }
        layers.push_back(std::move(layer));
    }
    return layers;
}

[[nodiscard]] Expected<void, PackProblem>
AppendStagedProvidersAndPacks(Span<const MountStageInput* const> providers, Span<const PackMountInput> declared_packs,
                              const ankerl::unordered_dense::map<Str, usize>& pack_idx, const PackPlan& plan,
                              bool verify_digests, i32& next_priority, StagedMountStack& staged) {
    if (staged.total_conversion.active) {
        for (const MountStageInput* prov : providers) {
            staged.total_conversion.suppressed_base_ids.push_back(prov->source_label);
        }
    } else {
        for (const MountStageInput* prov : providers) {
            staged.entries.push_back(StagedMountEntry{MountLayerKind::Provider, prov->source_label, std::nullopt,
                                                      prov->mount, next_priority});
            next_priority = core::SaturatingAdd(next_priority, kDefaultMountPriorityStep);
        }
    }
    for (const PlannedPack& entry : plan.order) {
        const PackMountInput& input = declared_packs[pack_idx.at(entry.id)];
        if (verify_digests) {
            if (auto ok = VerifyPackDigests(input.manifest, *input.mount); !ok) {
                return std::unexpected(std::move(ok.error()));
            }
        }
        staged.entries.push_back(
            StagedMountEntry{MountLayerKind::DeclaredPack, entry.id, input.manifest, input.mount, next_priority});
        next_priority = core::SaturatingAdd(next_priority, kDefaultMountPriorityStep);
    }
    return {};
}

} // namespace internal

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
        return internal::SatisfiesCaret(version, c);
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
    const usize d2 = text.find('.', d1 + 1u);
    if (d2 != StrView::npos && text.find('.', d2 + 1u) != StrView::npos) {
        return std::unexpected(Str{"semver requires major.minor[.patch]"});
    }
    auto maj = internal::ParseU32(text.substr(0u, d1));
    if (!maj) return std::unexpected(std::move(maj.error()));
    if (d2 == StrView::npos) {
        auto min = internal::ParseU32(text.substr(d1 + 1u));
        if (!min) return std::unexpected(std::move(min.error()));
        return SemVer{*maj, *min, 0u};
    }
    auto min = internal::ParseU32(text.substr(d1 + 1u, d2 - d1 - 1u));
    if (!min) return std::unexpected(std::move(min.error()));
    auto pat = internal::ParseU32(text.substr(d2 + 1u));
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
    usize pos = 0u;
    while (pos < text.size()) {
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == ',' || text[pos] == '\t')) ++pos;
        if (pos >= text.size()) break;
        const usize start = pos;
        while (pos < text.size() && text[pos] != ' ' && text[pos] != ',' && text[pos] != '\t') ++pos;
        auto c = internal::ParseSingleConstraint(text.substr(start, pos - start));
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
        spec = TrimAscii(spec.substr(1u));
    } else if (spec.front() == '!') {
        dep.kind = DependencyKind::Incompatible;
        spec = TrimAscii(spec.substr(1u));
    }
    const usize sp = spec.find_first_of(" \t");
    if (sp == StrView::npos) {
        dep.id = Str(spec);
        if (dep.id.empty()) return std::unexpected(Str{"missing dependency id"});
        return dep;
    }
    dep.id = Str(spec.substr(0u, sp));
    auto range = ParseSemVerRange(spec.substr(sp + 1u));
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
    if (auto r = internal::ParseManifestScalars(*sec, m); !r) return std::unexpected(std::move(r.error()));
    if (auto r = internal::ParseStringArray(*sec, "load_after", m.load_after); !r) return std::unexpected(r.error());
    if (auto r = internal::ParseStringArray(*sec, "conflicts", m.conflicts); !r) return std::unexpected(r.error());
    if (auto r = internal::ParseStringArray(*sec, "replaces", m.replaces); !r) return std::unexpected(r.error());
    if (auto r = internal::ParseStringArray(*sec, "capabilities", m.capabilities); !r)
        return std::unexpected(r.error());
    if (auto r = internal::ParseStringArray(*sec, "masks", m.masks); !r) return std::unexpected(r.error());
    for (Str& mask_path : m.masks) {
        auto norm = io::NormalizePath(mask_path);
        if (!norm) return std::unexpected(Str{"invalid mask path '"} + mask_path + "'");
        mask_path = std::move(*norm);
    }
    std::vector<Str> reset_names;
    if (auto r = internal::ParseStringArray(*sec, "reset", reset_names); !r) return std::unexpected(r.error());
    if (!reset_names.empty()) {
        auto mask = internal::ParseResetScopeNames(reset_names);
        if (!mask) return std::unexpected(std::move(mask.error()));
        m.reset_scopes = *mask | ResetScopeBit(ResetScope::HostContentFallback);
    } else if (m.kind == PackKind::TotalConversion) {
        m.reset_scopes = ResetScopeBit(ResetScope::All);
    }
    if (auto r = internal::ParseDependenciesNode(root, *sec, m.dependencies); !r) return std::unexpected(r.error());
    return m;
}

Expected<PackPlan, PackProblem> PackPlanner::Resolve(Span<const PackManifest> packs, SemVer current_sdk_version,
                                                     io::PackageOrder order) {
    std::vector<usize> active;
    ankerl::unordered_dense::map<Str, usize> by_id;
    Str active_tc_id;
    if (auto err = internal::CollectActiveAndCheckTc(packs, current_sdk_version, active, by_id, active_tc_id)) {
        return std::unexpected(std::move(*err));
    }
    if (auto err = internal::ValidateSemVerConstraints(packs, active, by_id)) {
        return std::unexpected(std::move(*err));
    }

    const std::vector<io::Package> io_pkgs = internal::BuildIoPackages(packs, by_id, active_tc_id);
    PackPlan plan{};
    auto planned = io::PlanPackages(io_pkgs, order, &plan.replaced_ids);
    if (!planned) {
        const auto& prob = planned.error();
        return std::unexpected(PackProblem{
            internal::MapIoProblemKind(prob.what),
            prob.package,
            prob.other,
            internal::FormatIoProblemDetail(prob),
        });
    }

    plan.order.reserve(planned->size());
    for (const io::PlannedPackage& entry : *planned) {
        const PackManifest& src = packs[by_id.at(entry.id)];
        plan.order.push_back(PlannedPack{entry.id, src.kind, entry.level});
    }
    return plan;
}

Expected<Str, Str> PackPlanner::ComputeContentDigest(const io::Mount& mount) {
    std::vector<Str> files;
    internal::CollectMountFiles(mount, {}, files);
    std::ranges::sort(files);

    core::SHA256Hasher hasher;
    const byte nul{0};
    for (const Str& path : files) {
        auto bytes = io::ReadText(mount, path, internal::kMaxCookManifestBytes);
        if (!bytes) return std::unexpected(Str{"failed reading file for digest: '"} + path + "'");
        hasher.Update(StrView{path});
        hasher.Update(ByteSpan{&nul, 1u});
        const Str len_str = std::to_string(bytes->size());
        hasher.Update(StrView{len_str});
        hasher.Update(ByteSpan{&nul, 1u});
        hasher.Update(StrView{*bytes});
        hasher.Update(ByteSpan{&nul, 1u});
    }
    return Str(internal::kSha256Prefix) + hasher.FinalizeHex();
}

Expected<void, Str> PackPlanner::VerifyContentDigest(const io::Mount& mount, StrView expected_digest) {
    if (!expected_digest.starts_with(internal::kSha256Prefix) ||
        !internal::IsLowerHex64(expected_digest.substr(internal::kSha256Prefix.size()))) {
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
    if (cook_manifest_json.empty() || cook_manifest_json.size() > internal::kMaxCookManifestBytes) {
        return std::unexpected(Str{"cook_manifest.json empty or oversized"});
    }
    yyjson_read_err err{};
    auto doc =
        core::raii::MakeUniqueResource(yyjson_read_opts(const_cast<char*>(cook_manifest_json.data()),
                                                        cook_manifest_json.size(), YYJSON_READ_NOFLAG, nullptr, &err),
                                       [](yyjson_doc* d) noexcept { yyjson_doc_free(d); });
    if (!doc) return std::unexpected(Str{"invalid cook_manifest.json"});
    yyjson_val* root = yyjson_doc_get_root(doc.Get());
    if (root == nullptr || !yyjson_is_obj(root)) return std::unexpected(Str{"invalid cook_manifest.json"});
    yyjson_val* fv = yyjson_obj_get(root, "format_version");
    const bool valid_v1 = (fv != nullptr) && ((yyjson_is_uint(fv) && yyjson_get_uint(fv) == 1u) ||
                                              (yyjson_is_sint(fv) && yyjson_get_sint(fv) == 1));
    if (!valid_v1) return std::unexpected(Str{"cook_manifest.json requires format_version = 1"});
    yyjson_val* entries = yyjson_obj_get(root, "entries");
    if (entries == nullptr) return {};
    if (yyjson_is_obj(entries)) return internal::VerifyCookEntriesObject(mount, entries);
    if (yyjson_is_arr(entries)) return internal::VerifyCookEntriesArray(mount, entries);
    return std::unexpected(Str{"cook_manifest.json entries must be object or array"});
}

Expected<StagedMountStack, PackProblem> PackPlanner::StageMountStack(Span<const MountStageInput> inputs,
                                                                     SemVer current_sdk_version, bool verify_digests,
                                                                     io::PackageOrder order, i32 base_priority) {
    std::vector<const MountStageInput*> providers;
    std::vector<const MountStageInput*> loose_dirs;
    std::vector<PackMountInput> declared_packs;

    for (const MountStageInput& in : inputs) {
        if (in.mount == nullptr) {
            return std::unexpected(
                PackProblem{PackProblemKind::InvalidManifest, in.source_label, {}, "null mount input"});
        }
        if (in.kind == MountLayerKind::Provider) {
            providers.push_back(&in);
        } else if (in.kind == MountLayerKind::LooseDirectory) {
            loose_dirs.push_back(&in);
        } else {
            auto manifest = internal::ReadDeclaredPackManifest(in);
            if (!manifest) return std::unexpected(std::move(manifest.error()));
            declared_packs.push_back(PackMountInput{std::move(*manifest), in.mount});
        }
    }

    std::vector<PackManifest> manifests;
    manifests.reserve(declared_packs.size());
    ankerl::unordered_dense::map<Str, usize> pack_idx;
    for (usize i = 0u; i < declared_packs.size(); ++i) {
        manifests.push_back(declared_packs[i].manifest);
        pack_idx.insert_or_assign(declared_packs[i].manifest.id, i);
    }

    auto plan = Resolve(manifests, current_sdk_version, order);
    if (!plan) return std::unexpected(std::move(plan.error()));

    StagedMountStack staged{};
    staged.replaced_ids = plan->replaced_ids;
    for (const PlannedPack& entry : plan->order) {
        if (entry.kind == PackKind::TotalConversion) {
            const PackManifest& tc = declared_packs[pack_idx.at(entry.id)].manifest;
            staged.total_conversion.active = true;
            staged.total_conversion.total_conversion_id = tc.id;
            staged.total_conversion.reset_scopes =
                tc.reset_scopes != 0u ? tc.reset_scopes : ResetScopeBit(ResetScope::All);
            staged.total_conversion.block_host_content_fallback = true;
            staged.total_conversion.suppressed_base_ids = plan->replaced_ids;
            break;
        }
    }

    i32 next_priority = base_priority;
    if (auto ok = internal::AppendStagedProvidersAndPacks(providers, declared_packs, pack_idx, *plan, verify_digests,
                                                          next_priority, staged);
        !ok) {
        return std::unexpected(std::move(ok.error()));
    }

    for (const MountStageInput* dir : loose_dirs) {
        staged.entries.push_back(StagedMountEntry{MountLayerKind::LooseDirectory, dir->source_label, std::nullopt,
                                                  dir->mount, next_priority});
        next_priority = core::SaturatingAdd(next_priority, kDefaultMountPriorityStep);
    }

    SemanticVfs blame_probe;
    (void)PublishSemanticVfs(blame_probe, staged);
    staged.conflicts = blame_probe.CollectConflicts();
    return staged;
}

std::vector<MountedPackInfo> PackPlanner::PublishMountStack(io::AsyncVFS& vfs, const StagedMountStack& staged,
                                                            std::vector<io::Vfs::mount_id>* previous_mount_ids) {
    if (previous_mount_ids != nullptr) {
        for (const io::Vfs::mount_id old_id : *previous_mount_ids) {
            (void)vfs.RemoveMount(old_id);
        }
        previous_mount_ids->clear();
    }
    std::vector<MountedPackInfo> mounted;
    mounted.reserve(staged.entries.size());
    for (const StagedMountEntry& entry : staged.entries) {
        io::Vfs::mount_id mid{};
        if (entry.mount != nullptr) {
            mid = vfs.AddMount(entry.mount, entry.priority, entry.id);
            if (previous_mount_ids != nullptr) previous_mount_ids->push_back(mid);
        }
        PackManifest manifest = entry.manifest.value_or(PackManifest{});
        if (manifest.id.empty()) manifest.id = entry.id;
        mounted.push_back(MountedPackInfo{std::move(manifest), entry.mount, mid, entry.priority});
    }
    return mounted;
}

u64 PackPlanner::PublishSemanticVfs(SemanticVfs& semantic_vfs, const StagedMountStack& staged) {
    return semantic_vfs.Publish(internal::BuildSemanticLayers(staged), staged.total_conversion);
}

Expected<std::vector<MountedPackInfo>, PackProblem>
PackPlanner::MountResolved(io::AsyncVFS& vfs, Span<const PackMountInput> inputs, SemVer current_sdk_version,
                           bool verify_digests, i32 base_priority, io::PackageOrder order) {
    std::vector<PackManifest> manifests;
    manifests.reserve(inputs.size());
    ankerl::unordered_dense::map<Str, usize> input_idx;
    for (usize i = 0u; i < inputs.size(); ++i) {
        manifests.push_back(inputs[i].manifest);
        input_idx.insert_or_assign(inputs[i].manifest.id, i);
    }

    auto plan = Resolve(manifests, current_sdk_version, order);
    if (!plan) return std::unexpected(std::move(plan.error()));

    // Validate every resolved pack privately BEFORE mutating AsyncVFS so failures leave vfs untouched.
    StagedMountStack staged{};
    staged.replaced_ids = plan->replaced_ids;
    i32 priority = base_priority;
    for (const PlannedPack& entry : plan->order) {
        const PackMountInput& input = inputs[input_idx.at(entry.id)];
        if (verify_digests && input.mount != nullptr) {
            if (auto ok = internal::VerifyPackDigests(input.manifest, *input.mount); !ok) {
                return std::unexpected(std::move(ok.error()));
            }
        }
        staged.entries.push_back(
            StagedMountEntry{MountLayerKind::DeclaredPack, entry.id, input.manifest, input.mount, priority});
        priority = core::SaturatingAdd(priority, kDefaultMountPriorityStep);
    }

    return PublishMountStack(vfs, staged);
}

Opt<Str> PackPlanner::FindPackScript(const io::Mount& mount, StrView stage_stem, usize max_bytes) {
    const Str nested = "scripts/" + Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, nested, max_bytes)) return std::move(*s);
    const Str root = Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, root, max_bytes)) return std::move(*s);
    return std::nullopt;
}

} // namespace modding
