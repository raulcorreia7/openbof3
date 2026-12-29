#pragma once

#include <engine/core/asset_store.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/mount.hpp>
#include <engine/modding/conflicts.hpp>

#include <functional>
#include <limits>
#include <memory>
#include <vector>

namespace modding {

inline constexpr core::usize kDefaultMaxSemanticAssetBytes = std::numeric_limits<core::usize>::max();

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

class SemanticVfs {
public:
    SemanticVfs();
    ~SemanticVfs();

    SemanticVfs(const SemanticVfs&) = delete;
    SemanticVfs& operator=(const SemanticVfs&) = delete;

    core::u64 Publish(std::vector<SemanticLayer> layers, TotalConversionIsolation isolation = {});

    [[nodiscard]] LookupResult Resolve(core::StrView virtual_path, const AssetValidatorFn& validator = {},
                                       core::usize max_bytes = kDefaultMaxSemanticAssetBytes) const;

    [[nodiscard]] LookupResult ResolveWithFallback(core::StrView virtual_path, const HostFallbackFn& fallback,
                                                   const AssetValidatorFn& validator = {},
                                                   core::usize max_bytes = kDefaultMaxSemanticAssetBytes) const;

    // Mount-first precedence: highest-priority mount wins regardless of extension; preferred extension wins within it.
    [[nodiscard]] LookupResult ResolveSemantic(core::SemanticNamespace ns, core::StrView logical_id,
                                               core::MovieResolveOptions movie_opts = {},
                                               const AssetValidatorFn& validator = {},
                                               core::usize max_bytes = 0u) const;

    [[nodiscard]] LookupResult ResolveSemanticWithFallback(core::SemanticNamespace ns, core::StrView logical_id,
                                                           const HostFallbackFn& fallback,
                                                           core::MovieResolveOptions movie_opts = {},
                                                           const AssetValidatorFn& validator = {},
                                                           core::usize max_bytes = 0u) const;

    [[nodiscard]] core::Opt<ConflictDiagnostic> Blame(core::StrView virtual_path) const;

    [[nodiscard]] std::vector<ConflictDiagnostic> CollectConflicts() const;

    void InvalidatePaths(core::Span<const core::StrView> paths);
    void InvalidateAll();

    [[nodiscard]] core::usize NegativeCacheSize() const;
    [[nodiscard]] TotalConversionIsolation Isolation() const;
    [[nodiscard]] bool IsTotalConversionActive() const;
    [[nodiscard]] core::u64 Generation() const;

private:
    struct Impl;
    core::HeapBox<Impl> m_impl;
};

} // namespace modding
