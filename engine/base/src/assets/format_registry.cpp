#include <engine/base/asset_store.hpp>

#include <cstring>
#include <utility>

namespace core {

FormatRegistry::FormatRegistry() {
    RegisterAdapter(kFormatRaw, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatRaw;
        out.bytes.assign(raw.begin(), raw.end());
        return out;
    });

    RegisterAdapter(kFormatZstd, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        auto decompressed = io::ZstdDecompress(raw);
        if (!decompressed) {
            return std::unexpected(AssetError::DecodeFailed);
        }
        AssetPayload out{};
        out.format = kFormatZstd;
        out.bytes = std::move(*decompressed);
        return out;
    });

    RegisterAdapter(kFormatUtf8, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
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

void FormatRegistry::RegisterAdapter(StrID format, FormatDecodeFn fn) {
    std::unique_lock lock(m_mtx);
    m_adapters.insert_or_assign(format, std::move(fn));
}

bool FormatRegistry::HasAdapter(StrID format) const {
    std::shared_lock lock(m_mtx);
    return m_adapters.contains(format);
}

Expected<AssetPayload, AssetError> FormatRegistry::Decode(StrID format, ByteSpan raw_bytes) const {
    FormatDecodeFn fn;
    {
        std::shared_lock lock(m_mtx);
        const auto it = m_adapters.find(format);
        if (it == m_adapters.end() || !it->second) {
            return std::unexpected(AssetError::UnknownFormat);
        }
        fn = it->second;
    }
    return fn(raw_bytes);
}

} // namespace core
