#pragma once

// Transport-agnostic release updater, Atom XML fallback, pending update staging,
// SHA-256 verification, and component manifest planning.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <functional>
#include <vector>

namespace client::updater {

inline constexpr core::StrView kDefaultUpdateChannel = "stable";
inline constexpr core::StrView kDefaultUpdateTarget = "auto";
inline constexpr core::StrView kPendingUpdateFileName = "pending_update.toml";
inline constexpr core::usize kSha256HexLength = 64u;
inline constexpr core::usize kDefaultMaxMetadataBytes = 256u * core::kBytesPerKiB;
inline constexpr core::i32 kComponentSchemaVersion = 1;
inline constexpr core::u32 kHttpStatusOk = 200u;
inline constexpr core::u32 kHttpStatusForbidden = 403u;
inline constexpr core::u32 kHttpStatusTooManyRequests = 429u;

struct SemanticVersion {
    core::u32 major = 0u;
    core::u32 minor = 0u;
    core::u32 patch = 0u;
    core::u32 tweak = 0u;
    core::Str prerelease;
    core::Str build_metadata;

    [[nodiscard]] bool IsPrerelease() const noexcept { return !prerelease.empty(); }
    [[nodiscard]] bool operator==(const SemanticVersion&) const noexcept = default;
};

struct ReleaseAsset {
    core::Str name;
    core::Str download_url;
    core::u64 size = 0u;
};

struct ReleaseInfo {
    core::Str tag;
    core::Str version;
    core::Str title;
    core::Str notes;
    bool draft = false;
    bool prerelease = false;
    std::vector<ReleaseAsset> assets;
    core::Opt<ReleaseAsset> matched_asset;
    core::Str checksum_url;
};

struct UpdateSourceConfig {
    core::Str repository;
    core::Str channel = core::Str{kDefaultUpdateChannel};
    core::Str target = core::Str{kDefaultUpdateTarget};
    bool allow_custom_source = false;
    core::Str feed_url;
    core::Str download_base;
    core::Str tag_prefix = "v";
};

struct UpdateFetchResponse {
    bool ok = false;
    core::u32 status_code = 0u;
    core::Str body;
    core::Str final_url;
    std::vector<core::Str> redirect_chain;
    core::Opt<core::u64> expected_size;
    bool truncated = false;
    core::Str error;
};

using UpdateChunkFn = std::function<bool(core::ByteSpan chunk)>;
using UpdateFetchFn = std::function<UpdateFetchResponse(core::StrView url, core::usize max_bytes)>;
using UpdateStreamFetchFn =
    std::function<UpdateFetchResponse(core::StrView url, core::usize max_bytes, const UpdateChunkFn& on_chunk)>;

struct SignedUpdateMetadata {
    core::Str version;
    core::Str target_platform;
    core::Str component;
    core::u32 abi_version = 0u;
    core::Str sha256_digest;
};

using UpdateSignatureVerifyFn = std::function<bool(core::ByteSpan canonical_payload, core::ByteSpan signature)>;

struct UpdateApplyRequest {
    SignedUpdateMetadata metadata;
    core::Str current_version;
    core::ByteSpan payload;
    core::ByteSpan signature;
};

using UpdateApplyCommitFn = std::function<core::Expected<void, core::Str>(const SignedUpdateMetadata& metadata,
                                                                          core::ByteSpan verified_payload)>;

struct UpdateCheckResult {
    bool ok = false;
    bool update_available = false;
    bool used_atom_fallback = false;
    core::Str current_version;
    ReleaseInfo release;
    core::Str formatted_changelog;
    core::Str error;
};

struct PendingUpdateRecord {
    core::Str version;
    core::Str tag;
    core::Str staging_dir;
    core::Str backup_dir;
    core::Str archive_sha256;
    bool apply_on_next_launch = false;
    bool forced = false;
    core::Str channel = core::Str{kDefaultUpdateChannel};
    core::Str target_platform;
    core::Str component;
    core::u32 abi_version = 0u;
    core::Str signature_hex;
};

using ReadStagedBytesFn = std::function<core::Expected<core::Str, core::Str>(core::StrView staging_dir)>;
using ApplyStagedCommitFn =
    std::function<core::Expected<void, core::Str>(const PendingUpdateRecord& record, core::ByteSpan verified_bytes)>;

enum class ComponentKind : core::u8 {
    Engine = 0u,
    GameModule,
    Assets,
    Mod,
};

[[nodiscard]] constexpr core::StrView ComponentKindName(ComponentKind kind) noexcept {
    switch (kind) {
    case ComponentKind::Engine:
        return "engine";
    case ComponentKind::GameModule:
        return "game_module";
    case ComponentKind::Assets:
        return "assets";
    case ComponentKind::Mod:
        return "mod";
    }
    return "unknown";
}

struct ComponentEntry {
    core::Str id;
    ComponentKind kind = ComponentKind::Assets;
    core::Str version;
    core::Str target;
    core::Opt<core::u32> abi_version;
    core::Str url;
    core::Str sha256;
    core::u64 size = 0u;
    core::Str destination;
    bool is_archive = false;
};

struct ComponentManifest {
    core::i32 schema = kComponentSchemaVersion;
    core::Str channel;
    std::vector<ComponentEntry> components;
};

struct InstalledComponent {
    core::Str id;
    ComponentKind kind = ComponentKind::Assets;
    core::Str version;
    core::Str sha256;
};

enum class ComponentPlanAction : core::u8 {
    Install = 0u,
    Upgrade,
    Repair,
};

struct ComponentPlanItem {
    ComponentEntry entry;
    ComponentPlanAction action = ComponentPlanAction::Install;
    core::Str installed_version;
};

struct ComponentUpdatePlan {
    bool ok = false;
    core::Str error;
    std::vector<ComponentPlanItem> items;
};

// Version parsing, comparison, and player-facing changelog formatting.
[[nodiscard]] core::Opt<SemanticVersion> ParseVersion(core::StrView text);
[[nodiscard]] core::i32 CompareVersions(const SemanticVersion& lhs, const SemanticVersion& rhs) noexcept;
[[nodiscard]] core::i32 CompareVersions(core::StrView lhs, core::StrView rhs) noexcept;
[[nodiscard]] core::Str StripVersionBuildMetadata(core::StrView version);
[[nodiscard]] core::Str FormatPlayerChangelog(core::StrView raw_notes, core::usize max_chars = 0u);

// Channel, URL, and SHA-256 verification helpers.
[[nodiscard]] bool IsValidUpdateChannel(core::StrView channel) noexcept;
[[nodiscard]] bool IsValidRepositorySlug(core::StrView repository) noexcept;
[[nodiscard]] bool IsAllowedUpdateUrl(core::StrView url, bool allow_custom_source) noexcept;
[[nodiscard]] bool IsValidSha256Hex(core::StrView hex) noexcept;
[[nodiscard]] bool ConstantTimeSha256HexEqual(core::StrView lhs, core::StrView rhs) noexcept;
[[nodiscard]] bool VerifySha256Hex(core::ByteSpan data, core::StrView expected_hex) noexcept;
[[nodiscard]] core::Opt<core::Str> ParseChecksumForAsset(core::StrView sums_text, core::StrView asset_name);

// Canonical signed metadata verification and mandatory fail-closed apply.
[[nodiscard]] core::Expected<core::Str, core::Str>
CanonicalizeSignedUpdateMetadata(const SignedUpdateMetadata& metadata);
[[nodiscard]] core::Expected<void, core::Str>
VerifySignedUpdateMetadata(const SignedUpdateMetadata& metadata, core::ByteSpan signature,
                           const UpdateSignatureVerifyFn& verify_signature);
[[nodiscard]] core::Expected<void, core::Str> ApplyUpdate(const UpdateApplyRequest& request,
                                                          const UpdateSignatureVerifyFn& verify_signature,
                                                          const UpdateApplyCommitFn& commit,
                                                          core::Opt<core::u32> expected_abi_version = std::nullopt);

// Release feed parsing and transport-agnostic update check (with HTTP 403 Atom XML fallback).
[[nodiscard]] core::Expected<UpdateFetchResponse, core::Str> FetchBounded(core::StrView url, core::usize max_bytes,
                                                                          bool allow_custom_source,
                                                                          const UpdateStreamFetchFn& stream_fetch);
[[nodiscard]] core::Expected<ReleaseInfo, core::Str>
ParseGitHubReleaseJson(core::StrView json, core::StrView target_substr = {},
                       core::StrView channel = kDefaultUpdateChannel, bool allow_custom_source = false);
[[nodiscard]] core::Expected<ReleaseInfo, core::Str>
ParseReleasesAtomXml(core::StrView xml, core::StrView tag_prefix = "v", core::StrView channel = kDefaultUpdateChannel);
[[nodiscard]] UpdateCheckResult CheckForUpdate(const UpdateSourceConfig& config, core::StrView current_version,
                                               const UpdateFetchFn& fetch);
[[nodiscard]] UpdateCheckResult CheckForUpdateStreaming(const UpdateSourceConfig& config, core::StrView current_version,
                                                        const UpdateStreamFetchFn& stream_fetch);

// Component manifest parsing and update planning.
[[nodiscard]] core::Opt<ComponentKind> ParseComponentKind(core::StrView text) noexcept;
[[nodiscard]] core::Expected<ComponentManifest, core::Str> ParseComponentManifestToml(core::StrView toml_text,
                                                                                      bool allow_custom_source = false);
[[nodiscard]] ComponentUpdatePlan
PlanComponentUpdates(const ComponentManifest& manifest, core::Span<const InstalledComponent> installed,
                     core::StrView target_triple, core::Span<const core::StrView> selected_ids = {},
                     core::Span<const ComponentKind> selected_kinds = {},
                     core::Opt<core::u32> expected_abi_version = std::nullopt, bool allow_custom_source = false);

// Pending next-launch update staging records (pending_update.toml) and fail-closed apply.
[[nodiscard]] core::Str SerializePendingUpdateToml(const PendingUpdateRecord& record);
[[nodiscard]] core::Expected<PendingUpdateRecord, core::Str> ParsePendingUpdateToml(core::StrView toml_text);
[[nodiscard]] core::Expected<void, core::Str> ValidatePendingUpdate(const PendingUpdateRecord& record);
[[nodiscard]] core::Expected<void, core::Str>
ApplyPendingUpdate(const PendingUpdateRecord& record, core::StrView current_version,
                   const UpdateSignatureVerifyFn& verify_signature, const ReadStagedBytesFn& read_staged_bytes,
                   const ApplyStagedCommitFn& commit, core::Opt<core::u32> expected_abi_version = std::nullopt);

} // namespace client::updater
