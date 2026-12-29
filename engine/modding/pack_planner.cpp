#include <engine/core/checked.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/modding/pack_planner.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <atomic>
#include <utility>

namespace modding {

using namespace core;

namespace internal {

constexpr StrView kSha256Prefix = "sha256:";
constexpr StrView kLegacyPk4Ext = ".pk4";
constexpr StrView kZipExt = ".zip";
constexpr usize kMaxManifestBytes = usize{16u} * kBytesPerMiB;
constexpr usize kMaxCookManifestBytes = usize{64u} * kBytesPerMiB;

std::atomic<u64> g_mount_stack_generation{0u};

[[nodiscard]] u64 NextMountStackGeneration() noexcept {
    return g_mount_stack_generation.fetch_add(1u, std::memory_order_relaxed) + 1u;
}

[[nodiscard]] char AsciiLower(char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') {
        return static_cast<char>(ch - 'A' + 'a');
    }
    return ch;
}

[[nodiscard]] Str ToLowerAscii(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(AsciiLower(ch));
    }
    return out;
}

struct CanonicalArchiveStem {
    Str stem{};
    bool is_legacy_pk4 = false;
};

[[nodiscard]] CanonicalArchiveStem ParseArchiveStem(StrView raw_path) {
    Str normalized;
    normalized.reserve(raw_path.size());
    for (const char ch : raw_path) {
        normalized.push_back(ch == '\\' ? '/' : ch);
    }
    while (!normalized.empty() && normalized.back() == '/') {
        normalized.pop_back();
    }
    const usize slash = normalized.find_last_of('/');
    const StrView base = (slash == StrView::npos) ? StrView{normalized} : StrView{normalized}.substr(slash + 1u);
    Str lower = ToLowerAscii(base);
    if (lower.ends_with(kLegacyPk4Ext)) {
        lower.resize(lower.size() - kLegacyPk4Ext.size());
        return CanonicalArchiveStem{std::move(lower), true};
    }
    if (lower.ends_with(kZipExt)) {
        lower.resize(lower.size() - kZipExt.size());
        return CanonicalArchiveStem{std::move(lower), false};
    }
    return CanonicalArchiveStem{std::move(lower), false};
}

[[nodiscard]] bool IsSafeScriptStem(StrView stage_stem) noexcept {
    return !stage_stem.empty() && !stage_stem.contains('/') && !stage_stem.contains('\\') &&
           !stage_stem.contains("..") && !stage_stem.contains(':') && !stage_stem.contains('\0');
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
    if (path.empty()) return std::unexpected(Str{"cook_manifest.json array entry requires string path"});
    if (!core::IsSha256Hex(expected_hex)) {
        return std::unexpected(Str{"invalid sha256 hex for cook entry '"} + Str(path) + "'");
    }
    auto bytes = io::ReadText(mount, path, kMaxCookManifestBytes);
    if (!bytes) {
        return std::unexpected(Str{"cook_manifest.json entry missing or unreadable: '"} + Str(path) + "'");
    }
    if (core::Sha256Hex(StrView{*bytes}) != expected_hex) {
        return std::unexpected(Str{"SHA-256 mismatch for '"} + Str(path) + "'");
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseStringArray(const core::toml::Table& tbl, StrView key, std::vector<Str>& out) {
    const auto* node = tbl.find(key);
    if (node == nullptr) return {};
    const auto* arr = node->AsArray();
    if (arr == nullptr) return std::unexpected(Str{"'"} + Str(key) + "' must be an array of strings");
    for (const auto& elem : *arr) {
        const auto sv = elem.AsString();
        if (!sv) return std::unexpected(Str{"'"} + Str(key) + "' elements must be strings");
        out.emplace_back(*sv);
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseDependenciesNode(const core::toml::Table& root, const core::toml::Table& section,
                                                        std::vector<PackDependency>& out) {
    if (const auto* deps_arr = section.find("dependencies")) {
        if (const auto* arr = deps_arr->AsArray()) {
            for (const auto& elem : *arr) {
                const auto sv = elem.AsString();
                if (!sv) return std::unexpected(Str{"dependencies array elements must be strings"});
                auto dep = PackPlanner::ParseDependencySpec(*sv);
                if (!dep) return std::unexpected(std::move(dep.error()));
                out.push_back(std::move(*dep));
            }
        }
    }
    if (const auto* deps_tbl = root.GetTable("dependencies")) {
        for (const auto& [k, v] : deps_tbl->entries) {
            const auto sv = v.AsString();
            if (!sv) return std::unexpected(Str{"[dependencies] values must be version range strings"});
            auto dep = PackPlanner::ParseDependencySpec(k + " " + Str(*sv));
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

[[nodiscard]] Expected<void, Str> ParseManifestScalars(const core::toml::Table& sec, PackManifest& m) {
    if (const auto* fv_node = sec.find("format_version")) {
        const auto fv = fv_node->AsI64();
        if (!fv || *fv != 1) {
            return std::unexpected(Str{"unsupported pack 'format_version'; expected 1"});
        }
        m.format_version = 1u;
    }
    const auto id = sec.GetString("id");
    if (!id || id->empty()) return std::unexpected(Str{"pack manifest requires non-empty 'id'"});
    m.id = Str(*id);

    if (const auto ver_str = sec.GetString("version")) {
        auto v = ParseSemVer(*ver_str);
        if (!v) return std::unexpected(std::move(v.error()));
        m.version = *v;
    }
    const auto sdk_str = sec.GetString("sdk_api_version").or_else([&] { return sec.GetString("requires_sdk"); });
    if (sdk_str) {
        auto v = ParseSemVer(*sdk_str);
        if (!v) return std::unexpected(std::move(v.error()));
        m.sdk_api_version = *v;
    }
    const auto kind_str = sec.GetString("kind").or_else([&] { return sec.GetString("type"); });
    if (kind_str) {
        auto k = sdk::ParsePackKind(*kind_str);
        if (!k) return std::unexpected(std::move(k.error().message));
        m.kind = *k;
    }
    if (const auto digest = sec.GetString("content_digest")) {
        if (!digest->starts_with(kSha256Prefix) || !core::IsSha256Hex(digest->substr(kSha256Prefix.size()))) {
            return std::unexpected(Str{"invalid content_digest format"});
        }
        m.content_digest = Str(*digest);
    }
    return {};
}

[[nodiscard]] PackProblemKind MapSdkProblemKind(sdk::PackProblemKind kind) noexcept {
    switch (kind) {
    case sdk::PackProblemKind::IncompatibleSdkApi:
        return PackProblemKind::IncompatibleSdkApi;
    case sdk::PackProblemKind::DuplicateID:
        return PackProblemKind::DuplicateID;
    case sdk::PackProblemKind::MissingDependency:
        return PackProblemKind::MissingDependency;
    case sdk::PackProblemKind::VersionTooOld:
        return PackProblemKind::VersionMismatch;
    case sdk::PackProblemKind::Conflict:
        return PackProblemKind::Conflict;
    case sdk::PackProblemKind::Cycle:
        return PackProblemKind::Cycle;
    }
    return PackProblemKind::Conflict;
}

[[nodiscard]] Opt<PackProblem> ValidateSemVerRanges(Span<const PackManifest> packs,
                                                    ankerl::unordered_dense::map<Str, usize>& out_by_id) {
    ankerl::unordered_dense::set<StrView> replaced;
    Str active_tc_id;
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
        if (p.kind == PackKind::TotalConversion && active_tc_id.empty()) active_tc_id = p.id;
    }
    if (!active_tc_id.empty()) {
        for (const PackManifest& p : packs) {
            if (p.kind == PackKind::Base && p.id != active_tc_id) replaced.insert(p.id);
        }
    }

    std::vector<usize> active;
    for (usize i = 0u; i < packs.size(); ++i) {
        const PackManifest& p = packs[i];
        if (replaced.contains(p.id)) continue;
        if (!out_by_id.emplace(p.id, i).second) {
            return PackProblem{PackProblemKind::DuplicateID, p.id, {}, "duplicate pack id '" + p.id + "'"};
        }
        active.push_back(i);
    }

    std::ranges::sort(active, [&](usize a, usize b) { return packs[a].id < packs[b].id; });
    for (const usize idx : active) {
        const PackManifest& p = packs[idx];
        for (const PackDependency& dep : p.dependencies) {
            if (dep.kind == DependencyKind::Incompatible) continue;
            const auto it = out_by_id.find(dep.id);
            if (it == out_by_id.end()) continue;
            if (!dep.range.Satisfies(packs[it->second].version)) {
                return PackProblem{PackProblemKind::VersionMismatch, p.id, dep.id,
                                   "pack '" + p.id + "' version constraint failed for '" + dep.id + "'"};
            }
        }
    }
    return std::nullopt;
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
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        return std::unexpected(Str{"pack manifest TOML parse error: "} + parsed.error());
    }
    const core::toml::Table& root = *parsed;
    const core::toml::Table* sec = root.GetTable("pack");
    if (sec == nullptr) sec = root.GetTable("mod");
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
    ankerl::unordered_dense::map<Str, usize> by_id;
    if (auto err = internal::ValidateSemVerRanges(packs, by_id)) {
        return std::unexpected(std::move(*err));
    }

    std::vector<sdk::PackResolveEntry> entries;
    entries.reserve(packs.size());
    for (const PackManifest& p : packs) {
        sdk::PackResolveEntry entry{};
        entry.id = p.id;
        entry.kind = p.kind;
        entry.version = io::Version{p.version.major, p.version.minor, p.version.patch};
        entry.sdk_api_version = io::Version{p.sdk_api_version.major, p.sdk_api_version.minor, p.sdk_api_version.patch};
        entry.after = p.load_after;
        entry.conflicts = p.conflicts;
        entry.replaces = p.replaces;
        for (const PackDependency& dep : p.dependencies) {
            if (dep.kind == DependencyKind::Required) {
                entry.depends.push_back(io::Dependency{dep.id, io::Version{0u, 0u, 0u}});
            } else if (dep.kind == DependencyKind::Optional) {
                entry.optional_depends.push_back(io::Dependency{dep.id, io::Version{0u, 0u, 0u}});
            } else if (dep.kind == DependencyKind::Incompatible) {
                const auto it = by_id.find(dep.id);
                if (it != by_id.end() && (dep.range.Empty() || dep.range.Satisfies(packs[it->second].version))) {
                    entry.conflicts.push_back(dep.id);
                }
            }
        }
        entries.push_back(std::move(entry));
    }

    const io::Version sdk_ver{current_sdk_version.major, current_sdk_version.minor, current_sdk_version.patch};
    auto plan = sdk::ResolveCanonicalPackOrder(entries, sdk_ver, order);
    if (!plan) {
        const auto& prob = plan.error();
        return std::unexpected(
            PackProblem{internal::MapSdkProblemKind(prob.kind), prob.pack_id, prob.other_id, prob.detail});
    }
    return std::move(*plan);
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
        !core::IsSha256Hex(expected_digest.substr(internal::kSha256Prefix.size()))) {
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
    auto parsed = sdk::ParseCookManifest(cook_manifest_json);
    if (!parsed) return std::unexpected(std::move(parsed.error().message));
    for (const sdk::CookEntryDigest& entry : parsed->entries) {
        if (auto ok = internal::VerifyOneCookEntry(mount, entry.path, entry.sha256); !ok) return ok;
    }
    return {};
}

std::vector<Str> FilterSupersededLegacyArchives(Span<const Str> archive_paths) {
    ankerl::unordered_dense::set<Str> superseding_stems;
    std::vector<internal::CanonicalArchiveStem> parsed;
    parsed.reserve(archive_paths.size());
    for (const Str& path : archive_paths) {
        internal::CanonicalArchiveStem info = internal::ParseArchiveStem(path);
        if (!info.is_legacy_pk4 && !info.stem.empty()) {
            superseding_stems.insert(info.stem);
        }
        parsed.push_back(std::move(info));
    }

    std::vector<Str> filtered;
    filtered.reserve(archive_paths.size());
    for (usize i = 0u; i < archive_paths.size(); ++i) {
        const internal::CanonicalArchiveStem& info = parsed[i];
        if (info.is_legacy_pk4 && !info.stem.empty() && superseding_stems.contains(info.stem)) {
            continue;
        }
        filtered.push_back(archive_paths[i]);
    }
    return filtered;
}

Expected<StagedMountStack, PackProblem> PackPlanner::StageMountStack(Span<const MountStageInput> inputs,
                                                                     SemVer current_sdk_version, bool verify_digests,
                                                                     io::PackageOrder order, i32 base_priority) {
    std::vector<const MountStageInput*> providers;
    std::vector<const MountStageInput*> assets_only;
    std::vector<const MountStageInput*> loose_dirs;
    std::vector<PackMountInput> declared_packs;

    for (const MountStageInput& in : inputs) {
        if (in.mount == nullptr) {
            return std::unexpected(
                PackProblem{PackProblemKind::InvalidManifest, in.source_label, {}, "null mount input"});
        }
        if (in.kind == MountLayerKind::Provider) {
            providers.push_back(&in);
        } else if (in.kind == MountLayerKind::AssetsOnly) {
            assets_only.push_back(&in);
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

    for (const MountStageInput* asset_pack : assets_only) {
        staged.entries.push_back(StagedMountEntry{MountLayerKind::AssetsOnly, asset_pack->source_label, std::nullopt,
                                                  asset_pack->mount, next_priority});
        next_priority = core::SaturatingAdd(next_priority, kDefaultMountPriorityStep);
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

std::vector<MountedPackInfo> PackPlanner::PublishMountStack(io::AsyncVFS& vfs, StagedMountStack& staged,
                                                            std::vector<io::Vfs::mount_id>* previous_mount_ids) {
    staged.generation = internal::NextMountStackGeneration();
    const StagedMountStack& const_staged = staged;
    if (previous_mount_ids != nullptr) {
        for (const io::Vfs::mount_id old_id : *previous_mount_ids) {
            (void)vfs.RemoveMount(old_id);
        }
        previous_mount_ids->clear();
    }
    std::vector<MountedPackInfo> mounted;
    mounted.reserve(const_staged.entries.size());
    for (const StagedMountEntry& entry : const_staged.entries) {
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

std::vector<MountedPackInfo> PackPlanner::PublishMountStack(io::AsyncVFS& vfs, const StagedMountStack& staged,
                                                            std::vector<io::Vfs::mount_id>* previous_mount_ids) {
    (void)internal::NextMountStackGeneration();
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
    if (!internal::IsSafeScriptStem(stage_stem)) return std::nullopt;
    const Str nested = "scripts/" + Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, nested, max_bytes)) return std::move(*s);
    const Str root = Str(stage_stem) + ".luau";
    if (auto s = io::ReadText(mount, root, max_bytes)) return std::move(*s);
    if (stage_stem == "control") {
        if (auto s = io::ReadText(mount, "scripts/mod.luau", max_bytes)) return std::move(*s);
        if (auto s = io::ReadText(mount, "mod.luau", max_bytes)) return std::move(*s);
    }
    return std::nullopt;
}

Opt<Str> PackPlanner::FindPackScript(const StagedMountEntry& entry, StrView stage_stem, usize max_bytes) {
    if (!entry.AllowsScripts() || entry.mount == nullptr) return std::nullopt;
    return FindPackScript(*entry.mount, stage_stem, max_bytes);
}

} // namespace modding
