#pragma once

// Unified pack manifest parser, semver range solver (backed by io::PlanPackages),
// SHA-256 content/cook verifier, and atomic staged AsyncVFS / SemanticVfs mounter.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/modding/semantic_vfs.hpp>

#include <compare>
#include <memory>
#include <vector>

namespace modding {

using core::Expected;
using core::i32;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::u32;
using core::u8;
using core::usize;

inline constexpr i32 kDefaultMountPriorityStep = 10;

struct SemVer {
    u32 major = 0;
    u32 minor = 0;
    u32 patch = 0;

    [[nodiscard]] constexpr auto operator<=>(const SemVer&) const noexcept = default;
};

enum class SemVerOp : u8 {
    Exact = 0, // =
    Ge,        // >=
    Gt,        // >
    Le,        // <=
    Lt,        // <
    Caret,     // ^
    Tilde,     // ~
};

struct SemVerConstraint {
    SemVerOp op = SemVerOp::Ge;
    SemVer version{};

    [[nodiscard]] bool Satisfies(SemVer candidate) const noexcept;
};

struct SemVerRange {
    std::vector<SemVerConstraint> constraints;

    [[nodiscard]] bool Empty() const noexcept { return constraints.empty(); }
    [[nodiscard]] bool Satisfies(SemVer candidate) const noexcept;
};

[[nodiscard]] Expected<SemVer, Str> ParseSemVer(StrView text);
[[nodiscard]] Str FormatSemVer(SemVer ver);
[[nodiscard]] Expected<SemVerRange, Str> ParseSemVerRange(StrView text);

enum class PackKind : u8 {
    Base = 0,
    Dlc,
    Mod,
    TotalConversion,
};

enum class DependencyKind : u8 {
    Required = 0,
    Optional,     // ?
    Incompatible, // !
};

struct PackDependency {
    Str id;
    DependencyKind kind = DependencyKind::Required;
    SemVerRange range{};
};

struct PackManifest {
    u32 format_version = 1u;
    Str id;
    SemVer version{};
    SemVer sdk_api_version{1, 0, 0};
    PackKind kind = PackKind::Mod;
    std::vector<PackDependency> dependencies;
    std::vector<Str> load_after;
    std::vector<Str> conflicts;
    std::vector<Str> replaces;
    std::vector<Str> capabilities;
    std::vector<Str> masks;
    u32 reset_scopes = 0u;
    Str content_digest;
};

enum class PackProblemKind : u8 {
    IncompatibleSdkApi = 0,
    DuplicateID,
    MissingDependency,
    VersionMismatch,
    Conflict,
    Cycle,
    DigestMismatch,
    InvalidManifest,
};

struct PackProblem {
    PackProblemKind kind = PackProblemKind::InvalidManifest;
    Str pack_id;
    Str other_id;
    Str detail;
};

struct PlannedPack {
    Str id;
    PackKind kind = PackKind::Mod;
    u32 priority_level = 0;

    [[nodiscard]] auto operator<=>(const PlannedPack&) const = default;
};

struct PackPlan {
    std::vector<PlannedPack> order;
    std::vector<Str> replaced_ids;
};

struct PackMountInput {
    PackManifest manifest{};
    std::shared_ptr<const io::Mount> mount;
};

struct MountedPackInfo {
    PackManifest manifest{};
    std::shared_ptr<const io::Mount> mount;
    io::Vfs::mount_id vfs_mount_id{};
    i32 priority = 0;
};

enum class MountLayerKind : u8 {
    Provider = 0,   // Base disc/archive providers (suppressed by exclusive TotalConversion)
    DeclaredPack,   // Declared pack or mod (--pack / --mod): MUST declare a valid pack.toml or mod.toml
    LooseDirectory, // Explicit loose override directory (--asset-dir)
};

struct MountStageInput {
    MountLayerKind kind = MountLayerKind::DeclaredPack;
    Str source_label{};
    std::shared_ptr<const io::Mount> mount{};
};

struct StagedMountEntry {
    MountLayerKind layer_kind = MountLayerKind::DeclaredPack;
    Str id{};
    Opt<PackManifest> manifest{};
    std::shared_ptr<const io::Mount> mount{};
    i32 priority = 0;
};

struct StagedMountStack {
    std::vector<StagedMountEntry> entries{}; // strictly monotonic priority, lowest -> highest
    std::vector<Str> replaced_ids{};
    TotalConversionIsolation total_conversion{};
    std::vector<ConflictDiagnostic> conflicts{};
};

class PackPlanner {
public:
    // Parses pack.toml / mod.toml into a PackManifest, supporting semver ranges, optional (?) and incompatible (!)
    // dependency specs, masked paths, and TotalConversion reset scopes.
    [[nodiscard]] static Expected<PackManifest, Str> ParseManifestToml(StrView toml_text);

    // Parses a single dependency expression such as "? base >=1.0.0 <2.0.0", "! conflict", or "core ^1.2.0".
    [[nodiscard]] static Expected<PackDependency, Str> ParseDependencySpec(StrView spec);

    // Resolves pack load order via io::PlanPackages with semver ranges, optional (?), incompatible (!),
    // load_after, replaces, and exclusive Layer 0 TotalConversion enforcement.
    [[nodiscard]] static Expected<PackPlan, PackProblem> Resolve(Span<const PackManifest> packs,
                                                                 SemVer current_sdk_version = {1, 0, 0},
                                                                 io::PackageOrder order = io::PackageOrder::ByLevel);

    // Computes deterministic "sha256:<64-hex>" digest over sorted non-excluded mount files.
    [[nodiscard]] static Expected<Str, Str> ComputeContentDigest(const io::Mount& mount);

    // Verifies mount contents against expected "sha256:<64-hex>" content_digest.
    [[nodiscard]] static Expected<void, Str> VerifyContentDigest(const io::Mount& mount, StrView expected_digest);

    // Verifies every file listed in cook_manifest.json (format_version = 1) entries against its SHA-256 digest.
    [[nodiscard]] static Expected<void, Str> VerifyCookManifest(const io::Mount& mount, StrView cook_manifest_json);

    // Privately stages and validates providers, declared packs/mods, and explicit loose directories
    // in ONE unified monotonic priority stack without mutating any live VFS.
    // Invalid declared packs fail fast instead of degrading to raw mounts.
    [[nodiscard]] static Expected<StagedMountStack, PackProblem>
    StageMountStack(Span<const MountStageInput> inputs, SemVer current_sdk_version = {1, 0, 0},
                    bool verify_digests = true, io::PackageOrder order = io::PackageOrder::ByLevel,
                    i32 base_priority = kDefaultMountPriorityStep);

    // Atomically publishes a pre-validated StagedMountStack to AsyncVFS, replacing any previous_mount_ids.
    [[nodiscard]] static std::vector<MountedPackInfo>
    PublishMountStack(io::AsyncVFS& vfs, const StagedMountStack& staged,
                      std::vector<io::Vfs::mount_id>* previous_mount_ids = nullptr);

    // Atomically publishes a pre-validated StagedMountStack to SemanticVfs (including masks and TC isolation).
    static core::u64 PublishSemanticVfs(SemanticVfs& semantic_vfs, const StagedMountStack& staged);

    // Resolves packs, privately verifies content_digest and cook_manifest.json, and atomically mounts them
    // into AsyncVFS in deterministic order.
    [[nodiscard]] static Expected<std::vector<MountedPackInfo>, PackProblem>
    MountResolved(io::AsyncVFS& vfs, Span<const PackMountInput> inputs, SemVer current_sdk_version = {1, 0, 0},
                  bool verify_digests = true, i32 base_priority = kDefaultMountPriorityStep,
                  io::PackageOrder order = io::PackageOrder::ByLevel);

    // Resolves either "scripts/<stage_stem>.luau" or "<stage_stem>.luau" from a pack mount.
    [[nodiscard]] static Opt<Str> FindPackScript(const io::Mount& mount, StrView stage_stem,
                                                 usize max_bytes = usize{4} << 20u);
};

} // namespace modding
