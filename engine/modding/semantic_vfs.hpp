#pragma once

// Semantic VFS lookup status, pack blame conflict diagnostics, negative-cache invalidation,
// and exclusive Layer 0 TotalConversion isolation.

#include <engine/core/asset_store.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/mount.hpp>

#include <functional>
#include <memory>
#include <shared_mutex>
#include <vector>

namespace modding {

inline constexpr core::usize kDefaultMaxSemanticAssetBytes = core::usize{64u} << 20u;

// Explicit lookup outcome: ONLY Missing falls through automatically to lower layers or host content.
// Masked, Invalid, and Unsupported stop resolution immediately and surface explicit diagnostics.
enum class LookupStatus : core::u8 {
    Found = 0,
    Missing,
    Masked,
    Invalid,
    Unsupported,
};

[[nodiscard]] constexpr core::StrView LookupStatusName(LookupStatus status) noexcept {
    switch (status) {
    case LookupStatus::Found:
        return "found";
    case LookupStatus::Missing:
        return "missing";
    case LookupStatus::Masked:
        return "masked";
    case LookupStatus::Invalid:
        return "invalid";
    case LookupStatus::Unsupported:
        return "unsupported";
    }
    return "unknown";
}

struct OverriddenClaim {
    core::Str pack_id{};
    core::i32 priority = 0;
    bool masked = false;

    [[nodiscard]] bool operator==(const OverriddenClaim&) const noexcept = default;
};

// Pack blame record showing which pack won a key/asset and every lower pack it overrode.
struct ConflictDiagnostic {
    core::Str key{};
    core::Str winning_pack_id{};
    core::i32 winning_priority = 0;
    LookupStatus winning_status = LookupStatus::Found;
    std::vector<OverriddenClaim> overridden{};

    [[nodiscard]] bool operator==(const ConflictDiagnostic&) const noexcept = default;
};

// Bitmask of subsystems reset when an exclusive Layer 0 TotalConversion activates.
enum class ResetScope : core::u32 {
    None = 0u,
    Catalogs = 1u << 0u,
    Scripts = 1u << 1u,
    Overlays = 1u << 2u,
    Caches = 1u << 3u,
    Locales = 1u << 4u,
    HostContentFallback = 1u << 5u,
    All = Catalogs | Scripts | Overlays | Caches | Locales | HostContentFallback,
};

[[nodiscard]] constexpr core::u32 ResetScopeBit(ResetScope scope) noexcept {
    return static_cast<core::u32>(scope);
}

[[nodiscard]] constexpr bool HasResetScope(core::u32 mask, ResetScope scope) noexcept {
    return (mask & ResetScopeBit(scope)) != 0u;
}

struct TotalConversionIsolation {
    bool active = false;
    core::Str total_conversion_id{};
    core::u32 reset_scopes = 0u;
    bool block_host_content_fallback = false;
    std::vector<core::Str> suppressed_base_ids{};
};

struct TotalConversionResetHooks {
    std::function<void()> reset_catalogs{};
    std::function<void()> reset_scripts{};
    std::function<void()> reset_overlays{};
    std::function<void()> reset_caches{};
    std::function<void()> reset_locales{};
};

// Executes each subsystem reset callback enabled in isolation.reset_scopes when isolation.active is true.
void ApplyTotalConversionReset(const TotalConversionIsolation& isolation, const TotalConversionResetHooks& hooks);

struct SemanticLayer {
    core::Str pack_id{};
    core::i32 priority = 0;
    std::shared_ptr<const io::Mount> mount{};
    core::StringSet masked_paths{};
    bool is_total_conversion = false;
    bool is_base_or_provider = false;
};

struct LookupResult {
    LookupStatus status = LookupStatus::Missing;
    core::Str canonical_path{};
    core::Str owner_pack_id{};
    core::i32 owner_priority = 0;
    std::vector<core::byte> bytes{};
    core::Str diagnostic{};

    [[nodiscard]] bool IsFound() const noexcept { return status == LookupStatus::Found; }
    [[nodiscard]] bool ShouldFallThrough() const noexcept { return status == LookupStatus::Missing; }
};

struct AssetValidationVerdict {
    LookupStatus status = LookupStatus::Found;
    core::Str diagnostic{};
};

using AssetValidatorFn = std::function<AssetValidationVerdict(core::StrView canonical_path, core::ByteSpan bytes)>;
using HostFallbackFn = std::function<core::Opt<std::vector<core::byte>>(core::StrView canonical_path)>;

// Layered semantic VFS with explicit LookupStatus, pack blame, negative-cache invalidation,
// and exclusive Layer 0 TotalConversion isolation.
class SemanticVfs {
public:
    SemanticVfs();
    ~SemanticVfs();

    SemanticVfs(const SemanticVfs&) = delete;
    SemanticVfs& operator=(const SemanticVfs&) = delete;

    // Atomically publishes a pre-validated layer stack and isolation policy, clearing cached lookups.
    core::u64 Publish(std::vector<SemanticLayer> layers, TotalConversionIsolation isolation = {});

    // Resolves a virtual path across layers. Only Missing falls through to lower layers.
    [[nodiscard]] LookupResult Resolve(core::StrView virtual_path, const AssetValidatorFn& validator = {},
                                       core::usize max_bytes = kDefaultMaxSemanticAssetBytes) const;

    // Resolves a virtual path and invokes fallback ONLY when status == Missing and TotalConversion
    // does not block host content fallback. Masked, Invalid, and Unsupported never fall back.
    [[nodiscard]] LookupResult ResolveWithFallback(core::StrView virtual_path, const HostFallbackFn& fallback,
                                                   const AssetValidatorFn& validator = {},
                                                   core::usize max_bytes = kDefaultMaxSemanticAssetBytes) const;

    // Extensionless semantic-namespace resolution under the single mount-first precedence rule:
    // highest-priority mount wins regardless of extension; within a mount, preferred extension wins.
    [[nodiscard]] LookupResult ResolveSemantic(core::SemanticNamespace ns, core::StrView logical_id,
                                               core::MovieResolveOptions movie_opts = {},
                                               const AssetValidatorFn& validator = {},
                                               core::usize max_bytes = 0u) const;

    // Mount-first semantic resolution with host fallback ONLY when status == Missing and TotalConversion
    // does not block host content fallback.
    [[nodiscard]] LookupResult ResolveSemanticWithFallback(core::SemanticNamespace ns, core::StrView logical_id,
                                                           const HostFallbackFn& fallback,
                                                           core::MovieResolveOptions movie_opts = {},
                                                           const AssetValidatorFn& validator = {},
                                                           core::usize max_bytes = 0u) const;

    // Returns pack blame for a single virtual path (winner + overridden lower layers).
    [[nodiscard]] core::Opt<ConflictDiagnostic> Blame(core::StrView virtual_path) const;

    // Enumerates all paths with multi-pack overrides or masks across the active stack, sorted by key.
    [[nodiscard]] std::vector<ConflictDiagnostic> CollectConflicts() const;

    // Invalidates cached lookup entries (including negative cache entries) for changed/removed paths.
    void InvalidatePaths(core::Span<const core::StrView> paths);
    void InvalidateAll();

    [[nodiscard]] core::usize NegativeCacheSize() const;
    [[nodiscard]] TotalConversionIsolation Isolation() const;
    [[nodiscard]] bool IsTotalConversionActive() const;
    [[nodiscard]] core::u64 Generation() const;

private:
    struct PublishedStack {
        core::u64 generation = 0u;
        std::vector<SemanticLayer> layers{};
        TotalConversionIsolation isolation{};
    };

    struct NegativeEntry {
        LookupStatus status = LookupStatus::Missing;
        core::Str owner_pack_id{};
        core::i32 owner_priority = 0;
        core::Str diagnostic{};
    };

    [[nodiscard]] std::shared_ptr<const PublishedStack> CurrentStack() const;

    mutable std::shared_mutex m_mutex{};
    std::shared_ptr<const PublishedStack> m_stack{};
    mutable core::StringMap<NegativeEntry> m_negative_cache{};
};

} // namespace modding
