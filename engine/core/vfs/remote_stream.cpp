#include <engine/core/json/json.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/remote_stream.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace io {
namespace {

using namespace core;

Expected<json::Value, VfsError> FetchMetadata(Str& base, StrView endpoint, const HttpRangeTransport& transport) {
    while (base.ends_with('/')) base.pop_back();
    if (base.empty() || !transport || base.find_first_of("?#") != Str::npos)
        return std::unexpected(VfsError::InvalidPath);
    auto response = transport(base + Str{endpoint}, std::nullopt);
    if (!response || response->status != HttpRangeResponse::kOK) return std::unexpected(VfsError::Io);
    if (response->body.empty()) return std::unexpected(VfsError::Corrupt);
    const StrView text{reinterpret_cast<const char*>(response->body.data()), response->body.size()};
    auto parsed = json::ParseText(text);
    if (!parsed) return std::unexpected(VfsError::Corrupt);
    return std::move(*parsed);
}

RangeFetchFn FetchRanges(Str url, u64 size, HttpRangeTransport transport) {
    return [url = std::move(url), size,
            transport = std::move(transport)](u64 offset, MutByteSpan out) -> Expected<usize, ReadError> {
        auto response = transport(url, HttpByteRange{offset, offset + out.size() - 1u});
        if (!response) return std::unexpected(response.error());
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

Opt<u64> ReadSize(const json::Value& entry, StrView field) {
    const auto* value = entry.find(field);
    return value ? value->AsU64() : std::nullopt;
}

} // namespace

RemoteRangeDiscSource::RemoteRangeDiscSource(u64 size, u32 sector_size, core::StrView sha256, RangeFetchFn fetch)
    : m_source(size, std::move(fetch)), m_sector_size(sector_size), m_sha256(sha256) {}

core::Expected<std::shared_ptr<RemoteRangeDiscSource>, VfsError>
RemoteRangeDiscSource::Connect(core::Str base_url, HttpRangeTransport transport) {
    auto info = FetchMetadata(base_url, "/api/v1/disc/info", transport);
    if (!info) return std::unexpected(info.error());
    const auto size = ReadSize(*info, "size");
    const auto sector_size = ReadSize(*info, "sector_size");
    const auto* digest = info->find("sha256");
    const auto sha256 = digest ? digest->AsString() : std::nullopt;
    if (!size || !*size || !sector_size || !*sector_size || *sector_size > std::numeric_limits<u32>::max() || !sha256 ||
        sha256->size() != core::kSha256HexLength || !std::ranges::all_of(*sha256, core::IsAsciiHex)) {
        return std::unexpected(VfsError::Corrupt);
    }
    auto fetch = FetchRanges(base_url + "/api/v1/disc/range", *size, std::move(transport));
    return std::shared_ptr<RemoteRangeDiscSource>(
        new RemoteRangeDiscSource(*size, static_cast<u32>(*sector_size), *sha256, std::move(fetch)));
}

core::Expected<std::shared_ptr<RemoteVfsMount>, VfsError> RemoteVfsMount::Connect(core::Str base_url,
                                                                                  HttpRangeTransport transport) {
    auto index = FetchMetadata(base_url, "/api/v1/vfs/index", transport);
    if (!index) return std::unexpected(index.error());
    const auto* entries = index->IsArray() ? &*index : index->find("entries");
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
        if (!path || !path->IsString() || !dir || !dir->IsBool() || !size) return std::unexpected(VfsError::Corrupt);
        const bool directory = *dir->AsBool();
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
    return std::make_unique<ChunkedRangeSource>(size, FetchRanges(m_prefix + EncodePath(*key), size, m_transport));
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
