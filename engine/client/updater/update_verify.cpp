#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace client::updater {
namespace {

using core::ByteSpan;
using core::c8;
using core::Expected;
using core::IsAsciiDigit;
using core::Opt;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

constexpr u8 kHexAlphaBase = 10u;
constexpr u8 kNibbleShiftBits = 4u;
constexpr usize kHexCharsPerByte = 2u;

[[nodiscard]] u8 HexNibbleUnchecked(c8 ch) noexcept {
    if (IsAsciiDigit(ch)) return static_cast<u8>(ch - '0');
    if (ch >= 'a' && ch <= 'f') return static_cast<u8>(ch - 'a' + kHexAlphaBase);
    return static_cast<u8>(ch - 'A' + kHexAlphaBase);
}

[[nodiscard]] Opt<core::SHA256Digest> ParseSha256Digest(StrView hex) noexcept {
    if (!IsValidSha256Hex(hex)) return std::nullopt;
    core::SHA256Digest out{};
    for (usize i = 0u; i < out.size(); ++i) {
        const u8 hi = HexNibbleUnchecked(hex[i * kHexCharsPerByte]);
        const u8 lo = HexNibbleUnchecked(hex[i * kHexCharsPerByte + 1u]);
        out[i] = static_cast<u8>((hi << kNibbleShiftBits) | lo);
    }
    return out;
}

[[nodiscard]] bool ConstantTimeDigestEqual(const core::SHA256Digest& lhs, const core::SHA256Digest& rhs) noexcept {
    u8 diff = 0u;
    for (usize i = 0u; i < lhs.size(); ++i) diff |= static_cast<u8>(lhs[i] ^ rhs[i]);
    return diff == 0u;
}

[[nodiscard]] bool SafeRepoPart(StrView part) noexcept {
    if (part.empty() || part == "." || part == ".." || part.front() == '-' || part.back() == '-') return false;
    return std::ranges::all_of(part, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || IsAsciiDigit(ch) || ch == '-' || ch == '_' ||
               ch == '.';
    });
}

} // namespace

namespace internal {

Expected<void, Str> ValidateFetchResponse(const UpdateFetchResponse& resp, usize max_bytes, bool allow_custom_source) {
    if (resp.truncated) return std::unexpected(Str{"update response was truncated"});
    if (resp.body.size() > max_bytes) {
        return std::unexpected(std::format("update response exceeded max_bytes limit ({})", max_bytes));
    }
    if (resp.expected_size.has_value() && static_cast<u64>(resp.body.size()) != *resp.expected_size) {
        return std::unexpected(Str{"update response size mismatch"});
    }
    for (const Str& hop : resp.redirect_chain) {
        if (!IsAllowedUpdateUrl(hop, allow_custom_source)) {
            return std::unexpected(std::format("update redirect URL is not allowed: '{}'", hop));
        }
    }
    if (!resp.final_url.empty() && !IsAllowedUpdateUrl(resp.final_url, allow_custom_source)) {
        return std::unexpected(std::format("update final URL is not allowed: '{}'", resp.final_url));
    }
    return {};
}

Expected<void, Str> ValidateReleaseUrls(const ReleaseInfo& info, bool allow_custom_source) {
    if (!info.checksum_url.empty() && !IsAllowedUpdateUrl(info.checksum_url, allow_custom_source)) {
        return std::unexpected(std::format("release checksum URL is not allowed: '{}'", info.checksum_url));
    }
    if (info.matched_asset.has_value() && !IsAllowedUpdateUrl(info.matched_asset->download_url, allow_custom_source)) {
        return std::unexpected(
            std::format("release asset download URL is not allowed: '{}'", info.matched_asset->download_url));
    }
    for (const ReleaseAsset& asset : info.assets) {
        if (!IsAllowedUpdateUrl(asset.download_url, allow_custom_source)) {
            return std::unexpected(std::format("release asset URL is not allowed: '{}'", asset.download_url));
        }
    }
    return {};
}

} // namespace internal

bool IsValidUpdateChannel(StrView channel) noexcept {
    const Str lower = ToLowerAscii(TrimAscii(channel));
    return lower == "stable" || lower == "beta" || lower == "dev" || lower == "prerelease";
}

bool IsValidRepositorySlug(StrView repository) noexcept {
    const usize slash = repository.find('/');
    if (slash == StrView::npos || slash == 0u || slash + 1u >= repository.size() ||
        repository.find('/', slash + 1u) != StrView::npos) {
        return false;
    }
    return SafeRepoPart(repository.substr(0u, slash)) && SafeRepoPart(repository.substr(slash + 1u));
}

bool IsAllowedUpdateUrl(StrView url, bool allow_custom_source) noexcept {
    constexpr StrView kHttpsPrefix = "https://";
    if (!url.starts_with(kHttpsPrefix)) return false;
    if (std::ranges::any_of(url, [](c8 ch) noexcept { return static_cast<u8>(ch) <= internal::kMinPrintableAscii; })) {
        return false;
    }
    const StrView after_scheme = url.substr(kHttpsPrefix.size());
    const usize host_end = after_scheme.find_first_of("/?#\\");
    const StrView authority = host_end == StrView::npos ? after_scheme : after_scheme.substr(0u, host_end);
    if (authority.empty() || authority.find('@') != StrView::npos) return false;
    if (allow_custom_source) return true;
    return core::EqualsIgnoreCaseAscii(authority, "api.github.com") ||
           core::EqualsIgnoreCaseAscii(authority, "github.com") ||
           core::EqualsIgnoreCaseAscii(authority, "objects.githubusercontent.com") ||
           core::EqualsIgnoreCaseAscii(authority, "release-assets.githubusercontent.com");
}

bool IsValidSha256Hex(StrView hex) noexcept {
    if (hex.size() != core::kSha256HexLength) return false;
    std::array<c8, core::kSha256HexLength> lower{};
    for (usize i = 0u; i < core::kSha256HexLength; ++i) lower[i] = core::ToLowerAscii(hex[i]);
    return core::IsSha256Hex(StrView{lower.data(), lower.size()});
}

bool ConstantTimeSha256HexEqual(StrView lhs, StrView rhs) noexcept {
    const auto left = ParseSha256Digest(lhs);
    const auto right = ParseSha256Digest(rhs);
    return left.has_value() && right.has_value() && ConstantTimeDigestEqual(*left, *right);
}

bool VerifySha256Hex(ByteSpan data, StrView expected_hex) noexcept {
    const auto expected = ParseSha256Digest(expected_hex);
    return expected.has_value() && ConstantTimeDigestEqual(core::Sha256(data), *expected);
}

Expected<Str, Str> CanonicalizeSignedUpdateMetadata(const SignedUpdateMetadata& metadata) {
    const StrView version = TrimAscii(metadata.version);
    const StrView target = TrimAscii(metadata.target_platform);
    const StrView component = TrimAscii(metadata.component);
    const StrView sha = TrimAscii(metadata.sha256_digest);
    if (version.empty() || internal::HasControlChars(version) || !ParseVersion(version)) {
        return std::unexpected(Str{"signed update metadata has invalid version"});
    }
    if (target.empty() || internal::HasControlChars(target)) {
        return std::unexpected(Str{"signed update metadata has invalid target_platform"});
    }
    if (component.empty() || internal::HasControlChars(component)) {
        return std::unexpected(Str{"signed update metadata has invalid component"});
    }
    if (!IsValidSha256Hex(sha)) {
        return std::unexpected(Str{"signed update metadata has invalid sha256_digest"});
    }
    return std::format(
        "engine-update-v1\nversion={}\ntarget_platform={}\ncomponent={}\nabi_version={}\nsha256_digest={}\n", version,
        ToLowerAscii(target), component, metadata.abi_version, ToLowerAscii(sha));
}

Expected<void, Str> VerifySignedUpdateMetadata(const SignedUpdateMetadata& metadata, ByteSpan signature,
                                               const UpdateSignatureVerifyFn& verify_signature) {
    if (!verify_signature) {
        return std::unexpected(Str{"update signature verification disabled: missing trusted verifier"});
    }
    if (signature.empty()) return std::unexpected(Str{"update signature is empty"});
    auto canonical = CanonicalizeSignedUpdateMetadata(metadata);
    if (!canonical) return std::unexpected(std::move(canonical.error()));
    const ByteSpan canonical_bytes = std::as_bytes(std::span{canonical->data(), canonical->size()});
    if (!verify_signature(canonical_bytes, signature)) {
        return std::unexpected(Str{"update cryptographic signature verification failed"});
    }
    return {};
}

Expected<void, Str> ApplyUpdate(const UpdateApplyRequest& request, const UpdateSignatureVerifyFn& verify_signature,
                                const UpdateApplyCommitFn& commit, Opt<u32> expected_abi_version) {
    if (!verify_signature) return std::unexpected(Str{"update apply disabled: missing trusted signature verifier"});
    if (!commit) return std::unexpected(Str{"update apply requires a commit callback"});
    if (!ParseVersion(request.current_version) || !ParseVersion(request.metadata.version)) {
        return std::unexpected(Str{"update apply version is invalid"});
    }
    if (CompareVersions(request.metadata.version, request.current_version) <= 0) {
        return std::unexpected(Str{"update version downgrade or reinstall rejected"});
    }
    if (expected_abi_version.has_value() && request.metadata.abi_version != *expected_abi_version) {
        return std::unexpected(std::format("update abi_version {} does not match expected {}",
                                           request.metadata.abi_version, *expected_abi_version));
    }
    if (auto sig_ok = VerifySignedUpdateMetadata(request.metadata, request.signature, verify_signature); !sig_ok) {
        return sig_ok;
    }
    if (!VerifySha256Hex(request.payload, request.metadata.sha256_digest)) {
        return std::unexpected(Str{"update payload failed SHA-256 verification"});
    }
    return commit(request.metadata, request.payload);
}

Expected<UpdateFetchResponse, Str> FetchBounded(StrView url, usize max_bytes, bool allow_custom_source,
                                                const UpdateStreamFetchFn& stream_fetch) {
    if (!stream_fetch) return std::unexpected(Str{"update fetch requires a streaming callback"});
    if (!IsAllowedUpdateUrl(url, allow_custom_source)) {
        return std::unexpected(std::format("update fetch URL is not allowed: '{}'", url));
    }
    Str streamed_body;
    usize received = 0u;
    bool oversized = false;
    const UpdateChunkFn on_chunk = [&](ByteSpan chunk) -> bool {
        if (chunk.size() > max_bytes || received > max_bytes - chunk.size()) {
            oversized = true;
            return false;
        }
        received += chunk.size();
        streamed_body.append(reinterpret_cast<const c8*>(chunk.data()), chunk.size());
        return true;
    };
    UpdateFetchResponse resp = stream_fetch(url, max_bytes, on_chunk);
    if (oversized) return std::unexpected(std::format("update response exceeded max_bytes limit ({})", max_bytes));
    if (!streamed_body.empty() && resp.body.empty()) resp.body = std::move(streamed_body);
    if (auto valid = internal::ValidateFetchResponse(resp, max_bytes, allow_custom_source); !valid) {
        return std::unexpected(std::move(valid.error()));
    }
    return resp;
}

} // namespace client::updater
