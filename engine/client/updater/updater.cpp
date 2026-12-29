#include <engine/core/strings.hpp>

#include "updater_internal.hpp"

#include <format>
#include <functional>
#include <utility>

namespace client::updater {
namespace {

using core::Expected;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::usize;

using InternalFetchFn = std::function<Expected<UpdateFetchResponse, Str>(StrView url, usize max_bytes)>;

[[nodiscard]] Str DefaultFeedUrl(StrView repository, StrView channel) {
    if (channel == "prerelease") return std::format("https://api.github.com/repos/{}/releases?per_page=1", repository);
    if (channel == "beta" || channel == "dev") {
        return std::format("https://api.github.com/repos/{}/releases?per_page=10", repository);
    }
    return std::format("https://api.github.com/repos/{}/releases/latest", repository);
}

[[nodiscard]] Str NormalizeDownloadBase(StrView raw, StrView repository) {
    Str base;
    if (!raw.empty()) {
        base = Str{TrimAscii(raw)};
    } else if (!repository.empty()) {
        base = std::format("https://github.com/{}/releases/download/", repository);
    }
    if (!base.empty() && !base.ends_with('/')) base.push_back('/');
    return base;
}

[[nodiscard]] bool ShouldTryAtomFallback(const UpdateFetchResponse& resp, const UpdateSourceConfig& config,
                                         StrView repository) noexcept {
    if (!config.feed_url.empty() || repository.empty()) return false;
    return !resp.ok || resp.status_code == kHttpStatusForbidden || resp.status_code == kHttpStatusTooManyRequests;
}

void FinalizeReleaseCheck(ReleaseInfo parsed, StrView download_base, StrView current_version, bool allow_custom_source,
                          bool used_atom_fallback, UpdateCheckResult& out) {
    if (parsed.checksum_url.empty() && !download_base.empty()) {
        parsed.checksum_url = std::format("{}{}/SHA256SUMS.txt", download_base, parsed.tag);
    }
    if (auto url_ok = internal::ValidateReleaseUrls(parsed, allow_custom_source); !url_ok) {
        out.error = std::move(url_ok.error());
        return;
    }
    out.release = std::move(parsed);
    out.formatted_changelog = FormatPlayerChangelog(out.release.notes);
    out.update_available = CompareVersions(out.release.version, current_version) > 0;
    out.used_atom_fallback = used_atom_fallback;
    out.ok = true;
}

[[nodiscard]] bool TryAtomFallback(const UpdateSourceConfig& config, StrView repository, StrView channel,
                                   StrView download_base, StrView current_version, const InternalFetchFn& fetch,
                                   UpdateCheckResult& out) {
    const Str atom_url = std::format("https://github.com/{}/releases.atom", repository);
    if (!IsAllowedUpdateUrl(atom_url, config.allow_custom_source)) return false;
    auto atom_resp = fetch(atom_url, kDefaultMaxMetadataBytes);
    if (!atom_resp) {
        out.error = std::move(atom_resp.error());
        return true;
    }
    if (!atom_resp->ok) return false;
    auto parsed = ParseReleasesAtomXml(atom_resp->body, config.tag_prefix, channel);
    if (!parsed) return false;
    FinalizeReleaseCheck(std::move(*parsed), download_base, current_version, config.allow_custom_source, true, out);
    return true;
}

[[nodiscard]] UpdateCheckResult RunUpdateCheck(const UpdateSourceConfig& config, StrView current_version,
                                               const InternalFetchFn& fetch) {
    UpdateCheckResult out{};
    out.current_version = Str{TrimAscii(current_version)};
    const Str channel = config.channel.empty() ? Str{kDefaultUpdateChannel} : ToLowerAscii(TrimAscii(config.channel));
    if (!IsValidUpdateChannel(channel)) {
        out.error = std::format("invalid update channel '{}'", channel);
        return out;
    }
    const Str repo = Str{TrimAscii(config.repository)};
    const Str custom_feed = Str{TrimAscii(config.feed_url)};
    if (custom_feed.empty() && !IsValidRepositorySlug(repo)) {
        out.error = std::format("invalid update repository '{}'", repo);
        return out;
    }
    if (!custom_feed.empty() && !config.allow_custom_source) {
        out.error = "custom feed_url requires allow_custom_source = true";
        return out;
    }
    const Str feed_url = custom_feed.empty() ? DefaultFeedUrl(repo, channel) : custom_feed;
    const Str download_base = NormalizeDownloadBase(config.download_base, repo);
    if (!IsAllowedUpdateUrl(feed_url, config.allow_custom_source) ||
        (!download_base.empty() && !IsAllowedUpdateUrl(download_base, config.allow_custom_source))) {
        out.error = "update source URL is not allowed";
        return out;
    }

    auto resp = fetch(feed_url, kDefaultMaxMetadataBytes);
    if (!resp) {
        out.error = std::move(resp.error());
        return out;
    }
    if (ShouldTryAtomFallback(*resp, config, repo) &&
        TryAtomFallback(config, repo, channel, download_base, out.current_version, fetch, out)) {
        return out;
    }
    if (!resp->ok) {
        out.error =
            resp->error.empty() ? std::format("release check failed (HTTP {})", resp->status_code) : resp->error;
        return out;
    }

    const Str target = ToLowerAscii(TrimAscii(config.target));
    const StrView target_substr = (target.empty() || target == kDefaultUpdateTarget) ? StrView{} : StrView{target};
    auto parsed = ParseGitHubReleaseJson(resp->body, target_substr, channel, config.allow_custom_source);
    if (!parsed) {
        out.error = std::move(parsed.error());
        return out;
    }
    FinalizeReleaseCheck(std::move(*parsed), download_base, out.current_version, config.allow_custom_source, false,
                         out);
    return out;
}

} // namespace

UpdateCheckResult CheckForUpdate(const UpdateSourceConfig& config, StrView current_version,
                                 const UpdateFetchFn& fetch) {
    if (!fetch) {
        UpdateCheckResult out{};
        out.current_version = Str{TrimAscii(current_version)};
        out.error = "update check requires a fetch callback";
        return out;
    }
    const InternalFetchFn bounded = [&config, &fetch](StrView url,
                                                      usize max_bytes) -> Expected<UpdateFetchResponse, Str> {
        UpdateFetchResponse resp = fetch(url, max_bytes);
        if (auto valid = internal::ValidateFetchResponse(resp, max_bytes, config.allow_custom_source); !valid) {
            return std::unexpected(std::move(valid.error()));
        }
        return resp;
    };
    return RunUpdateCheck(config, current_version, bounded);
}

} // namespace client::updater
