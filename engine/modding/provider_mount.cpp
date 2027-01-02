#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/modding/provider_mount.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace modding {

namespace {

constexpr i32 kPrefixedModMountPriority = 200;
constexpr core::cstr kMountProviderSymbol = "engine_get_mount_provider";
constexpr core::usize kMountProviderMinStructSize =
    offsetof(SdkMountProviderApi, free_bytes) + sizeof(SdkMountProviderApi::free_bytes);

[[nodiscard]] bool HasProviderField(const SdkMountProviderApi* api, core::usize end_offset) noexcept {
    return api != nullptr && static_cast<core::usize>(api->struct_size) >= end_offset;
}

[[nodiscard]] bool ValidateProviderApi(const SdkMountProviderApi* api) noexcept {
    if (api == nullptr) return false;
    if (api->abi_version != MOUNT_PROVIDER_ABI_VERSION) return false;
    if (static_cast<core::usize>(api->struct_size) < kMountProviderMinStructSize) return false;
    return api->provider_id != nullptr && api->provider_id[0] != '\0' && api->probe != nullptr &&
           api->mount != nullptr && api->unmount != nullptr && api->exists != nullptr && api->read_virtual != nullptr &&
           api->free_bytes != nullptr;
}

[[nodiscard]] bool SupportsDecodeAsset(const SdkMountProviderApi* api) noexcept {
    constexpr core::usize kDecodeEnd =
        offsetof(SdkMountProviderApi, decode_asset) + sizeof(SdkMountProviderApi::decode_asset);
    constexpr core::usize kFreeDecodedEnd =
        offsetof(SdkMountProviderApi, free_decoded_asset) + sizeof(SdkMountProviderApi::free_decoded_asset);
    return HasProviderField(api, kDecodeEnd) && HasProviderField(api, kFreeDecodedEnd) &&
           api->decode_asset != nullptr && api->free_decoded_asset != nullptr;
}

[[nodiscard]] core::u64 ReadProviderCapabilities(const SdkMountProviderApi* api) noexcept {
    constexpr core::usize kCapabilitiesEnd =
        offsetof(SdkMountProviderApi, capabilities) + sizeof(SdkMountProviderApi::capabilities);
    return HasProviderField(api, kCapabilitiesEnd) ? api->capabilities : 0u;
}

[[nodiscard]] bool SupportsStatVirtual(const SdkMountProviderApi* api) noexcept {
    constexpr core::usize kStatEnd =
        offsetof(SdkMountProviderApi, stat_virtual) + sizeof(SdkMountProviderApi::stat_virtual);
    return (ReadProviderCapabilities(api) & MOUNT_PROVIDER_CAP_STAT) != 0u && HasProviderField(api, kStatEnd) &&
           api->stat_virtual != nullptr;
}

[[nodiscard]] bool SupportsListVirtual(const SdkMountProviderApi* api) noexcept {
    constexpr core::usize kListEnd =
        offsetof(SdkMountProviderApi, list_virtual) + sizeof(SdkMountProviderApi::list_virtual);
    constexpr core::usize kFreeListEnd =
        offsetof(SdkMountProviderApi, free_list) + sizeof(SdkMountProviderApi::free_list);
    return (ReadProviderCapabilities(api) & MOUNT_PROVIDER_CAP_LIST) != 0u && HasProviderField(api, kListEnd) &&
           HasProviderField(api, kFreeListEnd) && api->list_virtual != nullptr && api->free_list != nullptr;
}

void AppendChildEntry(std::string_view raw_path, std::string_view prefix, std::vector<io::DirEntry>& out) {
    while (!raw_path.empty() && raw_path.front() == '/') raw_path.remove_prefix(1u);
    while (!prefix.empty() && prefix.front() == '/') prefix.remove_prefix(1u);
    while (!prefix.empty() && prefix.back() == '/') prefix.remove_suffix(1u);
    if (!prefix.empty()) {
        if (raw_path.size() <= prefix.size() || !raw_path.starts_with(prefix) || raw_path[prefix.size()] != '/') {
            return;
        }
        raw_path.remove_prefix(prefix.size() + 1u);
    }
    if (raw_path.empty()) return;
    const core::usize slash = raw_path.find('/');
    const bool is_dir = slash != std::string_view::npos;
    const std::string_view name = is_dir ? raw_path.substr(0u, slash) : raw_path;
    if (name.empty()) return;
    out.push_back(io::DirEntry{.name = std::string{name}, .directory = is_dir});
}

class PrefixedMount final : public io::Mount {
public:
    PrefixedMount(core::Str prefix, std::shared_ptr<const io::Mount> inner)
        : m_prefix(std::move(prefix)), m_inner(std::move(inner)) {}

    core::Expected<io::EntryInfo, io::VfsError> Stat(core::StrView path) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        if (path == m_prefix || (m_prefix.starts_with(path) && !path.empty() && m_prefix[path.size()] == '/')) {
            return io::EntryInfo{.size = 0u, .directory = true};
        }
        const auto rel = StripPrefix(path);
        if (!rel) return std::unexpected(io::VfsError::NotFound);
        return m_inner->Stat(*rel);
    }

    core::Expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(core::StrView path) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        const auto rel = StripPrefix(path);
        if (!rel || rel->empty()) return std::unexpected(io::VfsError::NotFound);
        return m_inner->Open(*rel);
    }

    core::Expected<void, io::VfsError> WithFile(core::StrView path, FileVisitor visit) const override {
        const auto rel = StripPrefix(path);
        if (!m_inner || !rel || rel->empty()) return std::unexpected(io::VfsError::NotFound);
        return m_inner->WithFile(*rel, visit);
    }

    core::Expected<std::vector<io::DirEntry>, io::VfsError> List(core::StrView directory) const override {
        if (!m_inner) return std::unexpected(io::VfsError::NotFound);
        if (directory.empty()) {
            const core::usize slash = m_prefix.find('/');
            const core::StrView top =
                slash == core::StrView::npos ? core::StrView{m_prefix} : core::StrView{m_prefix}.substr(0u, slash);
            return std::vector<io::DirEntry>{io::DirEntry{.name = core::Str{top}, .directory = true}};
        }
        if (directory == m_prefix) {
            return m_inner->List("");
        }
        if (m_prefix.starts_with(directory) && m_prefix[directory.size()] == '/') {
            const core::StrView rest = core::StrView{m_prefix}.substr(directory.size() + 1u);
            const core::usize slash = rest.find('/');
            const core::StrView child = slash == core::StrView::npos ? rest : rest.substr(0u, slash);
            return std::vector<io::DirEntry>{io::DirEntry{.name = core::Str{child}, .directory = true}};
        }
        const auto rel = StripPrefix(directory);
        if (!rel) return std::unexpected(io::VfsError::NotFound);
        return m_inner->List(*rel);
    }

private:
    [[nodiscard]] core::Opt<core::StrView> StripPrefix(core::StrView path) const noexcept {
        if (path == m_prefix) return core::StrView{};
        if (path.size() > m_prefix.size() && path.starts_with(m_prefix) && path[m_prefix.size()] == '/') {
            return path.substr(m_prefix.size() + 1u);
        }
        return std::nullopt;
    }

    core::Str m_prefix{};
    std::shared_ptr<const io::Mount> m_inner{};
};

class MemoryByteSource final : public io::ByteSource {
public:
    explicit MemoryByteSource(std::vector<std::byte> bytes) noexcept : m_bytes(std::move(bytes)) {}

    [[nodiscard]] core::u64 size() const noexcept override { return static_cast<core::u64>(m_bytes.size()); }

    [[nodiscard]] std::expected<core::usize, io::ReadError> ReadAt(core::u64 offset,
                                                                   std::span<std::byte> out) const override {
        if (offset >= m_bytes.size()) return core::usize{0u};
        const core::usize avail = m_bytes.size() - static_cast<core::usize>(offset);
        const core::usize count = std::min(avail, out.size());
        if (count > 0u) {
            std::memcpy(out.data(), m_bytes.data() + static_cast<core::usize>(offset), count);
        }
        return count;
    }

private:
    std::vector<std::byte> m_bytes;
};

class DynamicProviderMount final : public io::Mount {
public:
    DynamicProviderMount(platform::os::DynLib lib, const SdkMountProviderApi* api, void* ctx) noexcept
        : m_lib(std::move(lib)), m_api(api), m_ctx(ctx) {}

    ~DynamicProviderMount() override {
        if (m_api != nullptr && m_api->unmount != nullptr && m_ctx != nullptr) {
            m_api->unmount(m_ctx);
            m_ctx = nullptr;
        }
        m_lib.Close();
    }

    [[nodiscard]] std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        if (m_api == nullptr || m_ctx == nullptr) return std::unexpected(io::VfsError::Io);
        std::scoped_lock lock(m_mutex);
        if (SupportsStatVirtual(m_api)) {
            core::u64 sz = 0u;
            if (!m_api->stat_virtual(m_ctx, path.data(), path.size(), &sz)) {
                return std::unexpected(io::VfsError::NotFound);
            }
            return io::EntryInfo{.size = sz, .directory = false};
        }
        if (!m_api->exists(m_ctx, path.data(), path.size())) {
            return std::unexpected(io::VfsError::NotFound);
        }
        core::u8* raw = nullptr;
        core::usize len = 0u;
        if (!m_api->read_virtual(m_ctx, path.data(), path.size(), &raw, &len)) {
            return std::unexpected(io::VfsError::NotFound);
        }
        if (raw != nullptr) m_api->free_bytes(m_ctx, raw);
        return io::EntryInfo{.size = static_cast<core::u64>(len), .directory = false};
    }

    [[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError>
    Open(std::string_view path) const override {
        if (m_api == nullptr || m_ctx == nullptr) return std::unexpected(io::VfsError::Io);
        std::scoped_lock lock(m_mutex);
        core::u8* raw = nullptr;
        core::usize len = 0u;
        if (!m_api->read_virtual(m_ctx, path.data(), path.size(), &raw, &len)) {
            return std::unexpected(io::VfsError::NotFound);
        }
        std::vector<std::byte> copy(len);
        if (len > 0u && raw != nullptr) {
            std::memcpy(copy.data(), raw, len);
        }
        if (raw != nullptr) m_api->free_bytes(m_ctx, raw);
        return std::make_unique<MemoryByteSource>(std::move(copy));
    }

    [[nodiscard]] std::expected<std::vector<io::DirEntry>, io::VfsError>
    List(std::string_view directory) const override {
        if (m_api == nullptr || m_ctx == nullptr) return std::unexpected(io::VfsError::Io);
        if (!SupportsListVirtual(m_api)) return std::vector<io::DirEntry>{};
        std::scoped_lock lock(m_mutex);
        char** raw_paths = nullptr;
        core::usize count = 0u;
        if (!m_api->list_virtual(m_ctx, directory.data(), directory.size(), &raw_paths, &count)) {
            return std::vector<io::DirEntry>{};
        }
        auto free_guard = core::raii::MakeScopeExit([this, raw_paths, count] {
            if (raw_paths != nullptr) m_api->free_list(m_ctx, raw_paths, count);
        });
        std::vector<io::DirEntry> entries{};
        entries.reserve(count);
        for (core::usize i = 0u; i < count; ++i) {
            if (raw_paths != nullptr && raw_paths[i] != nullptr) {
                AppendChildEntry(raw_paths[i], directory, entries);
            }
        }
        std::ranges::sort(entries);
        const auto [dup_first, dup_last] = std::ranges::unique(entries);
        entries.erase(dup_first, dup_last);
        return entries;
    }

private:
    mutable std::mutex m_mutex{};
    platform::os::DynLib m_lib{};
    const SdkMountProviderApi* m_api = nullptr;
    void* m_ctx = nullptr;
};

core::Expected<std::pair<platform::os::DynLib, const SdkMountProviderApi*>, core::Str>
OpenProviderLibrary(core::StrView library_path) {
    core::Str resolved = platform::os::ResolveModulePath(library_path);
    if (resolved.empty()) resolved = core::Str{library_path};
    platform::os::DynLib lib;
    if (!lib.Open(resolved)) {
        return std::unexpected(core::Str{"failed to open mount provider: "} + resolved);
    }
    void* sym = lib.Symbol(kMountProviderSymbol);
    if (sym == nullptr) {
        return std::unexpected(core::Str{"mount provider missing symbol "} + kMountProviderSymbol);
    }
    const auto get_api = reinterpret_cast<SdkGetMountProviderFn>(sym);
    const SdkMountProviderApi* api = get_api != nullptr ? get_api() : nullptr;
    if (!ValidateProviderApi(api)) {
        return std::unexpected(core::Str{"mount provider failed SdkMountProviderApi ABI validation"});
    }
    return std::pair<platform::os::DynLib, const SdkMountProviderApi*>{std::move(lib), api};
}

} // namespace

std::shared_ptr<const io::Mount> MakePrefixedMount(core::Str prefix, std::shared_ptr<const io::Mount> inner) {
    return std::make_shared<PrefixedMount>(std::move(prefix), std::move(inner));
}

core::Expected<LoadedProviderInfo, core::Str> ProbeMountProvider(core::StrView library_path,
                                                                 core::StrView source_path) {
    auto opened = OpenProviderLibrary(library_path);
    if (!opened) return std::unexpected(std::move(opened.error()));
    const SdkMountProviderApi* api = opened->second;
    const core::Str src{source_path};
    const bool ok = api->probe(src.c_str());
    return LoadedProviderInfo{core::Str{api->provider_id}, api->abi_version, ok};
}

core::Expected<std::shared_ptr<const io::Mount>, core::Str>
MountFromProviderApi(const SdkMountProviderApi* api, core::StrView source_path, const void* host_services) {
    if (!ValidateProviderApi(api)) {
        return std::unexpected(core::Str{"mount provider failed SdkMountProviderApi ABI validation"});
    }
    const core::Str src{source_path};
    if (!api->probe(src.c_str())) {
        return std::unexpected(core::Str{"mount provider rejected source path: "} + src);
    }
    void* ctx = api->mount(src.c_str(), host_services);
    if (ctx == nullptr) {
        return std::unexpected(core::Str{"mount provider failed to mount source: "} + src);
    }
    return std::make_shared<DynamicProviderMount>(platform::os::DynLib{}, api, ctx);
}

core::Expected<std::shared_ptr<const io::Mount>, core::Str>
LoadMountProvider(core::StrView library_path, core::StrView source_path, const void* host_services) {
    auto opened = OpenProviderLibrary(library_path);
    if (!opened) return std::unexpected(std::move(opened.error()));
    const SdkMountProviderApi* api = opened->second;
    const core::Str src{source_path};
    if (!api->probe(src.c_str())) {
        return std::unexpected(core::Str{"mount provider rejected source path: "} + src);
    }
    void* ctx = api->mount(src.c_str(), host_services);
    if (ctx == nullptr) {
        return std::unexpected(core::Str{"mount provider failed to mount source: "} + src);
    }
    return std::make_shared<DynamicProviderMount>(std::move(opened->first), api, ctx);
}

core::Expected<DecodedProviderAsset, core::Str> DecodeWithProviderApi(const SdkMountProviderApi* api,
                                                                      core::StrView format_id, core::ByteSpan raw) {
    if (format_id.empty() || raw.empty()) {
        return std::unexpected(core::Str{"mount provider decode requires non-empty format_id and raw bytes"});
    }
    if (!ValidateProviderApi(api)) {
        return std::unexpected(core::Str{"mount provider failed SdkMountProviderApi ABI validation"});
    }
    if (!SupportsDecodeAsset(api)) {
        return std::unexpected(core::Str{"mount provider does not implement decode_asset"});
    }
    const core::Str fmt{format_id};
    SdkDecodedAsset decoded{};
    decoded.struct_size = sizeof(SdkDecodedAsset);
    const bool ok =
        api->decode_asset(nullptr, fmt.c_str(), reinterpret_cast<const core::u8*>(raw.data()), raw.size(), &decoded);
    if (!ok) {
        api->free_decoded_asset(nullptr, &decoded);
        return std::unexpected(core::Str{"mount provider failed to decode asset format: "} + fmt);
    }
    DecodedProviderAsset out{};
    out.format_id = decoded.format_id != nullptr ? core::Str{decoded.format_id} : fmt;
    out.width = decoded.width;
    out.height = decoded.height;
    out.channels = decoded.channels;
    out.sample_rate = decoded.sample_rate;
    out.payload.resize(decoded.payload_size);
    if (decoded.payload_size > 0u && decoded.payload != nullptr) {
        std::memcpy(out.payload.data(), decoded.payload, decoded.payload_size);
    }
    api->free_decoded_asset(nullptr, &decoded);
    return out;
}

core::Expected<DecodedProviderAsset, core::Str> DecodeWithMountProvider(core::StrView library_path,
                                                                        core::StrView format_id, core::ByteSpan raw) {
    if (format_id.empty() || raw.empty()) {
        return std::unexpected(core::Str{"mount provider decode requires non-empty format_id and raw bytes"});
    }
    auto opened = OpenProviderLibrary(library_path);
    if (!opened) return std::unexpected(std::move(opened.error()));
    return DecodeWithProviderApi(opened->second, format_id, raw);
}

// The module VFS exposes stat and range reads only. Pin a deterministic inventory
// beside the order manifest so discovery observes the same mounts as the files.
static Expected<io::NamedBytes, Str> PackInventory(const io::Mount& mount, const Str& prefix) {
    constexpr core::usize kIndexBytes = core::kBytesPerMiB;
    Str index;
    const auto files = mount.ListFiles("assets");
    if (!files && files.error() != io::VfsError::NotFound) return std::unexpected("Cannot index " + prefix);
    if (files) {
        for (const auto& file : *files) {
            if (file.find_first_of("\r\n") != Str::npos || file.size() >= kIndexBytes - index.size())
                return std::unexpected("Invalid asset inventory in " + prefix);
            index += file;
            index.push_back('\n');
        }
    }
    const auto bytes = std::as_bytes(std::span{index});
    return io::NamedBytes{prefix + "/.assets", {bytes.begin(), bytes.end()}};
}

Expected<ScriptPacks, Str> PrepareScriptPacks(const StagedMountStack& staged, bool allow_scripts) {
    ScriptPacks scripts;
    if (!allow_scripts) return scripts;
    Str order_manifest;
    std::vector<io::NamedBytes> manifests;
    ankerl::unordered_dense::set<Str> seen;
    for (const StagedMountEntry& entry : staged.entries) {
        if (!entry.AllowsScripts()) continue;
        const auto id = io::NormalizePath(entry.id);
        if (!entry.mount || !id || entry.id.find_first_of("/\\;") != Str::npos || *id == ".pack_order" ||
            id->starts_with(' ') || id->ends_with(' ') || !seen.insert(*id).second) {
            return std::unexpected(Str{"invalid or duplicate script pack id: "} + entry.id);
        }
        const Str prefix = Str{"mods/"} + *id;
        auto inventory = PackInventory(*entry.mount, prefix);
        if (!inventory) return std::unexpected(inventory.error());
        manifests.push_back(std::move(*inventory));
        scripts.packs.emplace_back(prefix, MakePrefixedMount(prefix, entry.mount));
        order_manifest += prefix;
        order_manifest.push_back('\n');
    }
    const auto bytes = std::as_bytes(std::span{order_manifest});
    manifests.push_back({"mods/.pack_order", {bytes.begin(), bytes.end()}});
    auto order = io::MakeMemoryMount(std::move(manifests));
    if (!order) return std::unexpected(Str{"cannot create script pack order"});
    scripts.order = std::move(*order);
    return scripts;
}

io::Vfs ScriptPacks::Pin() const {
    io::Vfs pinned;
    for (const auto& pack : packs) pinned.Add(pack.second, kPrefixedModMountPriority);
    if (order) pinned.Add(order, kPrefixedModMountPriority + 1);
    return pinned;
}

io::Vfs PublishPackOrderMounts(io::AsyncVFS& vfs, const ScriptPacks& scripts, std::vector<io::Vfs::mount_id>* out_ids) {
    for (const auto& [prefix, provider] : scripts.packs) {
        const auto id = vfs.AddMount(provider, kPrefixedModMountPriority, prefix);
        if (out_ids) out_ids->push_back(id);
    }
    if (scripts.order) {
        const auto id = vfs.AddMount(scripts.order, kPrefixedModMountPriority + 1, "mods/.pack_order");
        if (out_ids) out_ids->push_back(id);
    }
    return scripts.Pin();
}

} // namespace modding
