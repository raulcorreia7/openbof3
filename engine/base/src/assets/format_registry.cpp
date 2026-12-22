#include <engine/base/asset_store.hpp>

#include <cstring>
#include <utility>

namespace core {

FormatAdapterRegistry::FormatAdapterRegistry() {
    register_adapter(kFormatRaw, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatRaw;
        out.bytes.assign(raw.begin(), raw.end());
        return out;
    });

    register_adapter(kFormatZstd, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        auto decompressed = io::zstd_decompress(raw);
        if (!decompressed) {
            return std::unexpected(AssetError::DecodeFailed);
        }
        AssetPayload out{};
        out.format = kFormatZstd;
        out.bytes = std::move(*decompressed);
        return out;
    });

    register_adapter(kFormatUtf8, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatUtf8;
        out.bytes.assign(raw.begin(), raw.end());
        out.text.resize(raw.size());
        if (!raw.empty()) {
            std::memcpy(out.text.data(), raw.data(), raw.size());
        }
        return out;
    });
}

void FormatAdapterRegistry::register_adapter(StrID format, FormatDecodeFn fn) {
    std::unique_lock lock(mtx_);
    adapters_.insert_or_assign(format, std::move(fn));
}

bool FormatAdapterRegistry::has_adapter(StrID format) const {
    std::shared_lock lock(mtx_);
    return adapters_.contains(format);
}

Expected<AssetPayload, AssetError> FormatAdapterRegistry::decode(StrID format, ByteSpan raw_bytes) const {
    FormatDecodeFn fn;
    {
        std::shared_lock lock(mtx_);
        const auto it = adapters_.find(format);
        if (it == adapters_.end() || !it->second) {
            return std::unexpected(AssetError::UnknownFormat);
        }
        fn = it->second;
    }
    return fn(raw_bytes);
}

} // namespace core
