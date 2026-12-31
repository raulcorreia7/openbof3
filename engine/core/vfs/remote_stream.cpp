#include <engine/core/json/json.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/remote_stream.hpp>

#include <algorithm>
#include <limits>
#include <mutex>
#include <utility>

namespace io {
namespace {

using namespace core;

Expected<json::Value, VfsError> FetchMetadata(Str& base, StrView endpoint, const HttpConditionalTransport& transport) {
    while (base.ends_with('/')) base.pop_back();
    if (base.empty() || !transport || base.find_first_of("?#") != Str::npos)
        return std::unexpected(VfsError::InvalidPath);
    auto response = transport(base + Str{endpoint}, HttpRequestOptions{});
    if (!response || response->status != HttpRangeResponse::kOK) return std::unexpected(VfsError::Io);
    if (response->body.empty()) return std::unexpected(VfsError::Corrupt);
    const StrView text{reinterpret_cast<const char*>(response->body.data()), response->body.size()};
    auto parsed = json::ParseText(text);
    if (!parsed) return std::unexpected(VfsError::Corrupt);
    return std::move(*parsed);
}

HttpConditionalTransport AdaptTransport(HttpRangeTransport transport) {
    if (!transport) return {};
    return [transport = std::move(transport)](StrView url, const HttpRequestOptions& req) {
        return transport(url, req.range);
    };
}

RangeFetchFn FetchRanges(Str url, u64 size, Str expected_etag, HttpConditionalTransport transport) {
    return [url = std::move(url), size, expected_etag = std::move(expected_etag),
            transport = std::move(transport)](u64 offset, MutByteSpan out) -> Expected<usize, ReadError> {
        const HttpRequestOptions req{
            .range = HttpByteRange{offset, offset + out.size() - 1u},
            .if_match = expected_etag,
            .if_range = expected_etag,
        };
        auto response = transport(url, req);
        if (!response) return std::unexpected(response.error());
        if (response->status == HttpRangeResponse::kPreconditionFailed) {
            return std::unexpected(ReadError::SourceFailed);
        }
        if (!expected_etag.empty() && !response->etag.empty() && response->etag != expected_etag) {
            return std::unexpected(ReadError::SourceFailed);
        }
        // A server ignoring Range can only satisfy a request for the entire object.
        const bool whole = offset == 0u && out.size() == size && response->status == HttpRangeResponse::kOK;
        if ((!whole && response->status != HttpRangeResponse::kPartialContent) || response->body.size() != out.size()) {
            return std::unexpected(ReadError::SourceFailed);
        }
        std::ranges::copy(response->body, out.begin());
        return out.size();
    };
}

Expected<Str, VfsError> RemotePath(StrView path, bool directory) {
    // Reject pre-escaped segments so another URL decode cannot introduce traversal.
    if (path.contains('%')) return std::unexpected(VfsError::InvalidPath);
    auto key = directory ? NormalizeDirectory(path) : NormalizePath(path);
    if (!key) return std::unexpected(VfsError::InvalidPath);
    return std::move(*key);
}

Str EncodePath(StrView path) {
    constexpr StrView kHex = "0123456789ABCDEF";
    constexpr u8 kNibbleBits = 4u;
    constexpr u8 kNibbleMask = 0x0fu;
    Str encoded;
    for (const char ch : path) {
        if (IsAsciiAlpha(ch) || IsAsciiDigit(ch) || StrView{"/-._~"}.contains(ch)) {
            encoded += ch;
        } else {
            const auto value = static_cast<u8>(ch);
            encoded += '%';
            encoded += kHex[value >> kNibbleBits];
            encoded += kHex[value & kNibbleMask];
        }
    }
    return encoded;
}

constexpr usize kRemoteDiscMaxCachedChunks = 512u;
constexpr usize kRemoteDiscMaxReadaheadChunks = 8u;

struct SharedRemoteDiscRegistry {
    std::mutex mutex{};
    core::StringMap<std::weak_ptr<RemoteRangeDiscSource>> by_url{};
};

SharedRemoteDiscRegistry& GlobalRemoteDiscRegistry() {
    static SharedRemoteDiscRegistry reg{};
    return reg;
}

Str NormalizeBaseUrl(Str base) {
    while (base.ends_with('/')) base.pop_back();
    return base;
}

void PruneExpiredEntriesLocked(core::StringMap<std::weak_ptr<RemoteRangeDiscSource>>& by_url) {
    for (auto it = by_url.begin(); it != by_url.end();) {
        if (it->second.expired()) {
            it = by_url.erase(it);
        } else {
            ++it;
        }
    }
}

Opt<u64> ReadSize(const json::Value& entry, StrView field) {
    const auto* value = entry.find(field);
    return value ? value->AsU64() : std::nullopt;
}

Opt<StrView> ReadNonEmptyString(const json::Value& entry, StrView field) {
    const auto* value = entry.find(field);
    if (!value) return std::nullopt;
    const auto str = value->AsString();
    return (str && !str->empty()) ? str : std::nullopt;
}

Opt<StrView> ResolveDiscDigest(const json::Value& info) {
    if (const auto* digest = info.find("sha256")) {
        const auto sha256 = digest->AsString();
        if (!sha256 || sha256->size() != core::kSha256HexLength || !std::ranges::all_of(*sha256, core::IsAsciiHex)) {
            return std::nullopt;
        }
        return sha256;
    }
    if (const auto etag = ReadNonEmptyString(info, "etag")) return etag;
    return ReadNonEmptyString(info, "serial");
}

} // namespace

RemoteRangeDiscSource::RemoteRangeDiscSource(u64 size, u32 sector_size, core::StrView sha256, core::StrView etag,
                                             RangeFetchFn fetch)
    : m_source(size, std::move(fetch), ChunkedRangeSource::kDefaultChunkSize, kRemoteDiscMaxCachedChunks,
               kRemoteDiscMaxReadaheadChunks),
      m_sector_size(sector_size), m_sha256(sha256), m_etag(etag) {}

core::Expected<std::shared_ptr<RemoteRangeDiscSource>, VfsError>
RemoteRangeDiscSource::Connect(core::Str base_url, HttpRangeTransport transport) {
    return ConnectConditional(std::move(base_url), AdaptTransport(std::move(transport)));
}

core::Expected<std::shared_ptr<RemoteRangeDiscSource>, VfsError>
RemoteRangeDiscSource::ConnectConditional(core::Str base_url, HttpConditionalTransport transport) {
    Str normalized = NormalizeBaseUrl(std::move(base_url));
    if (normalized.empty() || !transport || normalized.find_first_of("?#") != Str::npos) {
        return std::unexpected(VfsError::InvalidPath);
    }

    auto& registry = GlobalRemoteDiscRegistry();
    {
        std::scoped_lock lock{registry.mutex};
        PruneExpiredEntriesLocked(registry.by_url);
        if (const auto it = registry.by_url.find(normalized); it != registry.by_url.end()) {
            if (auto existing = it->second.lock()) return existing;
        }
    }

    Str query_base = normalized;
    auto info = FetchMetadata(query_base, "/api/v1/disc/info", transport);
    if (!info) return std::unexpected(info.error());
    auto size = ReadSize(*info, "size");
    if (!size) size = ReadSize(*info, "total_bytes");
    const auto sector_size = ReadSize(*info, "sector_size");
    const auto digest = ResolveDiscDigest(*info);
    const auto etag = ReadNonEmptyString(*info, "etag").value_or(StrView{});
    if (!size || !*size || !sector_size || !*sector_size || *sector_size > std::numeric_limits<u32>::max() || !digest) {
        return std::unexpected(VfsError::Corrupt);
    }
    auto fetch = FetchRanges(normalized + "/api/v1/disc/range", *size, Str{etag}, std::move(transport));
    auto created = std::shared_ptr<RemoteRangeDiscSource>(
        new RemoteRangeDiscSource(*size, static_cast<u32>(*sector_size), *digest, etag, std::move(fetch)));

    std::scoped_lock lock{registry.mutex};
    if (const auto it = registry.by_url.find(normalized); it != registry.by_url.end()) {
        if (auto existing = it->second.lock()) return existing;
    }
    registry.by_url.insert_or_assign(std::move(normalized), created);
    return created;
}

core::Expected<std::shared_ptr<RemoteVfsMount>, VfsError> RemoteVfsMount::Connect(core::Str base_url,
                                                                                  HttpRangeTransport transport) {
    return ConnectConditional(std::move(base_url), AdaptTransport(std::move(transport)));
}

core::Expected<std::shared_ptr<RemoteVfsMount>, VfsError>
RemoteVfsMount::ConnectConditional(core::Str base_url, HttpConditionalTransport transport) {
    auto index = FetchMetadata(base_url, "/api/v1/vfs/index", transport);
    if (!index) return std::unexpected(index.error());
    const json::Value* entries = nullptr;
    if (index->IsArray()) {
        entries = &*index;
    } else if (const auto* by_entries = index->find("entries")) {
        entries = by_entries;
    } else if (const auto* by_files = index->find("files")) {
        entries = by_files;
    }
    if (!entries || !entries->IsArray()) return std::unexpected(VfsError::Corrupt);

    auto mount = std::shared_ptr<RemoteVfsMount>(new RemoteVfsMount);
    mount->m_prefix = base_url + "/api/v1/vfs/";
    mount->m_transport = std::move(transport);
    auto& names = mount->m_entries;
    names.reserve(entries->AsArray()->size());
    for (const auto& entry : *entries->AsArray()) {
        const auto* path = entry.find("path");
        const auto* dir = entry.find("directory");
        const auto size = ReadSize(entry, "size");
        if (!path || !path->IsString() || (dir && !dir->IsBool()) || !size) return std::unexpected(VfsError::Corrupt);
        const bool directory = dir ? *dir->AsBool() : false;
        auto key = RemotePath(*path->AsString(), directory);
        if (!key || key->empty()) return std::unexpected(VfsError::InvalidPath);
        names.emplace_back(std::move(*key), EntryInfo{directory ? 0u : *size, directory});
    }

    std::ranges::sort(names, [](const auto& a, const auto& b) { return a.first < b.first; });
    for (core::usize i = 1u; i < names.size(); ++i) {
        if (names[i - 1u].first == names[i].first) return std::unexpected(VfsError::Ambiguous);
    }

    // Explicit directories may be empty. File-only indexes still imply all parent directories.
    std::vector<core::Str> implied_dirs;
    for (const auto& [path, info] : names) {
        for (auto slash = path.find('/'); slash != core::Str::npos; slash = path.find('/', slash + 1u)) {
            implied_dirs.push_back(path.substr(0u, slash));
        }
    }
    std::ranges::sort(implied_dirs);
    implied_dirs.erase(std::unique(implied_dirs.begin(), implied_dirs.end()), implied_dirs.end());
    for (auto& dir_path : implied_dirs) {
        const auto it = std::ranges::lower_bound(names, dir_path, {}, &std::pair<core::Str, EntryInfo>::first);
        if (it != names.end() && it->first == dir_path) {
            if (!it->second.directory) return std::unexpected(VfsError::Ambiguous);
        } else {
            names.emplace(it, std::move(dir_path), EntryInfo{0u, true});
        }
    }
    return mount;
}

core::Expected<EntryInfo, VfsError> RemoteVfsMount::Stat(core::StrView path) const {
    auto key = RemotePath(path, path.empty() || path.ends_with('/') || path.ends_with('\\'));
    if (!key) return std::unexpected(key.error());
    if (key->empty()) return EntryInfo{0u, true};
    const auto it = std::ranges::lower_bound(m_entries, *key, {}, &std::pair<core::Str, EntryInfo>::first);
    if (it == m_entries.end() || it->first != *key) return std::unexpected(VfsError::NotFound);
    return it->second;
}

core::Expected<std::unique_ptr<ByteSource>, VfsError> RemoteVfsMount::Open(core::StrView path) const {
    auto key = RemotePath(path, false);
    if (!key) return std::unexpected(key.error());
    const auto it = std::ranges::lower_bound(m_entries, *key, {}, &std::pair<core::Str, EntryInfo>::first);
    if (it == m_entries.end() || it->first != *key || it->second.directory) return std::unexpected(VfsError::NotFound);
    const u64 size = it->second.size;
    return std::make_unique<ChunkedRangeSource>(size, FetchRanges(m_prefix + EncodePath(*key), size, {}, m_transport));
}

core::Expected<std::vector<DirEntry>, VfsError> RemoteVfsMount::List(core::StrView directory) const {
    auto prefix = RemotePath(directory, true);
    if (!prefix) return std::unexpected(prefix.error());
    if (!prefix->empty()) {
        const auto it = std::ranges::lower_bound(m_entries, *prefix, {}, &std::pair<core::Str, EntryInfo>::first);
        if (it == m_entries.end() || it->first != *prefix || !it->second.directory)
            return std::unexpected(VfsError::NotFound);
        *prefix += '/';
    }
    std::vector<DirEntry> result;
    for (auto it = std::ranges::lower_bound(m_entries, *prefix, {}, &std::pair<core::Str, EntryInfo>::first);
         it != m_entries.end() && it->first.starts_with(*prefix); ++it) {
        const auto name = core::StrView{it->first}.substr(prefix->size());
        if (!name.contains('/')) result.push_back({core::Str{name}, it->second.directory});
    }
    return result;
}

} // namespace io
