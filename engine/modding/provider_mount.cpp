#include <engine/modding/provider_mount.hpp>

#include <cstring>
#include <mutex>
#include <vector>

namespace modding {

namespace {

constexpr core::cstr kMountProviderSymbol = "engine_get_mount_provider";

[[nodiscard]] bool ValidateProviderApi(const SdkMountProviderApi* api) noexcept {
    if (api == nullptr) return false;
    if (api->abi_version != MOUNT_PROVIDER_ABI_VERSION) return false;
    if (api->struct_size < sizeof(SdkMountProviderApi)) return false;
    return api->provider_id != nullptr && api->provider_id[0] != '\0' && api->probe != nullptr &&
           api->mount != nullptr && api->unmount != nullptr && api->exists != nullptr && api->read_virtual != nullptr &&
           api->free_bytes != nullptr;
}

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
    DynamicProviderMount(core::DynLib lib, const SdkMountProviderApi* api, void* ctx) noexcept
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

    [[nodiscard]] std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        return std::vector<io::DirEntry>{};
    }

private:
    mutable std::mutex m_mutex{};
    core::DynLib m_lib{};
    const SdkMountProviderApi* m_api = nullptr;
    void* m_ctx = nullptr;
};

core::Expected<std::pair<core::DynLib, const SdkMountProviderApi*>, core::Str>
OpenProviderLibrary(core::StrView library_path) {
    core::Str resolved = core::ResolveModulePath(library_path);
    if (resolved.empty()) resolved = core::Str{library_path};
    core::DynLib lib;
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
    return std::pair<core::DynLib, const SdkMountProviderApi*>{std::move(lib), api};
}

} // namespace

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

core::Expected<DecodedProviderAsset, core::Str> DecodeWithMountProvider(core::StrView library_path,
                                                                        core::StrView format_id, core::ByteSpan raw) {
    if (format_id.empty() || raw.empty()) {
        return std::unexpected(core::Str{"mount provider decode requires non-empty format_id and raw bytes"});
    }
    auto opened = OpenProviderLibrary(library_path);
    if (!opened) return std::unexpected(std::move(opened.error()));
    const SdkMountProviderApi* api = opened->second;
    if (api->decode_asset == nullptr || api->free_decoded_asset == nullptr) {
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

} // namespace modding
