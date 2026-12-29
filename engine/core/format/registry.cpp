#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace core {

struct FormatRegistry::Impl {
    mutable std::shared_mutex mtx;
    ankerl::unordered_dense::map<StrID, FormatDecodeFn> adapters;
};

FormatRegistry::FormatRegistry() : m_impl(MakeHeapBox<Impl>()) {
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

FormatRegistry::~FormatRegistry() = default;

void FormatRegistry::RegisterAdapter(StrID format, FormatDecodeFn fn) {
    std::unique_lock lock(m_impl->mtx);
    m_impl->adapters.insert_or_assign(format, std::move(fn));
}

bool FormatRegistry::HasAdapter(StrID format) const {
    std::shared_lock lock(m_impl->mtx);
    return m_impl->adapters.contains(format);
}

Expected<AssetPayload, AssetError> FormatRegistry::Decode(StrID format, ByteSpan raw_bytes) const {
    FormatDecodeFn fn;
    {
        std::shared_lock lock(m_impl->mtx);
        const auto it = m_impl->adapters.find(format);
        if (it == m_impl->adapters.end() || !it->second) {
            return std::unexpected(AssetError::UnknownFormat);
        }
        fn = it->second;
    }
    return fn(raw_bytes);
}

} // namespace core
