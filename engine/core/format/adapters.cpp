#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/lru_cache.hpp>

#include "codecs.hpp"

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace core {

namespace {

Expected<AssetPayload, AssetError> DecodeCsv(ByteSpan raw) {
    auto csv = std::make_shared<DecodedCSV>();
    const StrView text{reinterpret_cast<const char*>(raw.data()), raw.size()};
    std::vector<Str> row;
    Str cell;
    for (char ch : text) {
        if (ch == '\r') continue;
        if (ch == ',') {
            row.push_back(std::move(cell));
            cell.clear();
        } else if (ch == '\n') {
            row.push_back(std::move(cell));
            cell.clear();
            if (!row.empty()) csv->rows.push_back(std::move(row));
            row.clear();
        } else {
            cell.push_back(ch);
        }
    }
    if (!cell.empty() || !row.empty()) {
        row.push_back(std::move(cell));
        csv->rows.push_back(std::move(row));
    }

    AssetPayload out{};
    out.format = kFormatCsv;
    out.custom = std::move(csv);
    return out;
}

Expected<AssetPayload, AssetError> DecodeTextPassthrough(StrID fmt, ByteSpan raw) {
    AssetPayload out{};
    out.format = fmt;
    out.text.resize(raw.size());
    if (!raw.empty()) std::memcpy(out.text.data(), raw.data(), raw.size());
    return out;
}

Expected<AssetPayload, AssetError> DecodeKtx2(ByteSpan raw) {
    auto header = detail::DecodeKtx2Levels(raw);
    if (!header) return std::unexpected(header.error());

    AssetPayload out{};
    out.format = kFormatKtx2;
    // Keep the original container only when no CPU-readable pixels are available.
    if (header->rgba8_level0.empty()) out.bytes.assign(raw.begin(), raw.end());
    out.custom = std::make_shared<DecodedKTX2Header>(std::move(*header));
    return out;
}

template <class Target> void RegisterStandardAdaptersImpl(Target& target) {
    target.RegisterAdapter(kFormatPng, &detail::DecodePng);
    target.RegisterAdapter(kFormatJpeg, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatJpeg, raw); });
    target.RegisterAdapter(kFormatJpg, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatJpg, raw); });
    target.RegisterAdapter(kFormatBmp, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatBmp, raw); });
    target.RegisterAdapter(kFormatGif, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatGif, raw); });
    target.RegisterAdapter(kFormatTga, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatTga, raw); });
    target.RegisterAdapter(kFormatWebp, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatWebp, raw); });
    target.RegisterAdapter(kFormatQoi, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatQoi, raw); });
    target.RegisterAdapter(kFormatImage, [](ByteSpan raw) { return detail::DecodeImagePayload(kFormatImage, raw); });
    target.RegisterAdapter(kFormatKtx2, &DecodeKtx2);
    target.RegisterAdapter(kFormatWebm, &detail::DecodeWebmContainer);
    target.RegisterAdapter(kFormatToml, [](ByteSpan raw) { return DecodeTextPassthrough(kFormatToml, raw); });
    target.RegisterAdapter(kFormatJson, [](ByteSpan raw) { return DecodeTextPassthrough(kFormatJson, raw); });
    target.RegisterAdapter(kFormatCsv, &DecodeCsv);
}
} // namespace

void RegisterStandardFormatAdapters(FormatRegistry& registry) {
    RegisterStandardAdaptersImpl(registry);
}

void RegisterStandardFormatAdapters(AssetSystem& store) {
    RegisterStandardAdaptersImpl(store);
}

struct AsyncTextureDecoder::Impl {
    JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    BoundedLRUCache<StrID, std::shared_ptr<const DecodedImage>> cache;
    ankerl::unordered_dense::set<StrID> in_flight;
    u64 active_jobs = 0u;
    std::atomic<u64> completed_decodes{0u};

    Impl(JobSystem& js, usize max_entries, usize max_bytes) : jobs(js), cache(max_entries, max_bytes) {}
};

AsyncTextureDecoder::AsyncTextureDecoder(JobSystem& jobs, usize max_entries, usize max_bytes)
    : m_impl(std::make_unique<Impl>(jobs, max_entries, max_bytes)) {}

AsyncTextureDecoder::~AsyncTextureDecoder() {
    WaitAll();
}

bool AsyncTextureDecoder::PrefetchPng(StrID asset_id, std::vector<byte> encoded_png) {
    if (encoded_png.empty()) return false;
    {
        std::scoped_lock lock(m_impl->mtx);
        if (m_impl->cache.contains(asset_id) || m_impl->in_flight.contains(asset_id)) {
            return false;
        }
        m_impl->in_flight.insert(asset_id);
        ++m_impl->active_jobs;
    }

    Impl* impl = m_impl.get();
    impl->jobs.SubmitAsync([impl, asset_id, bytes = std::move(encoded_png)](u32) {
        std::shared_ptr<const DecodedImage> decoded_img;
        auto decoded = detail::DecodePng(ByteSpan{bytes.data(), bytes.size()});
        if (decoded && decoded->custom) {
            decoded_img = std::static_pointer_cast<const DecodedImage>(decoded->custom);
        }

        {
            std::scoped_lock lock(impl->mtx);
            impl->in_flight.erase(asset_id);
            if (decoded_img) {
                const usize cost = decoded_img->rgba8.size() + sizeof(DecodedImage);
                (void)impl->cache.Put(asset_id, std::move(decoded_img), cost);
                impl->completed_decodes.fetch_add(1u, std::memory_order_relaxed);
            }
            --impl->active_jobs;
            impl->cv.notify_all();
        }
    });
    return true;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::TryGet(StrID asset_id) {
    std::scoped_lock lock(m_impl->mtx);
    auto* found = m_impl->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::WaitFor(StrID asset_id) {
    std::unique_lock lock(m_impl->mtx);
    m_impl->cv.wait(lock, [this, asset_id] { return !m_impl->in_flight.contains(asset_id); });
    auto* found = m_impl->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

bool AsyncTextureDecoder::Invalidate(StrID asset_id) {
    std::scoped_lock lock(m_impl->mtx);
    return m_impl->cache.erase(asset_id);
}

void AsyncTextureDecoder::clear() {
    WaitAll();
    std::scoped_lock lock(m_impl->mtx);
    m_impl->cache.clear();
}

void AsyncTextureDecoder::WaitAll() {
    if (!m_impl) return;
    std::unique_lock lock(m_impl->mtx);
    m_impl->cv.wait(lock, [this] { return m_impl->active_jobs == 0u; });
}

AsyncTextureCacheStats AsyncTextureDecoder::Stats() const {
    std::scoped_lock lock(m_impl->mtx);
    const LRUCacheStats s = m_impl->cache.Stats();
    return AsyncTextureCacheStats{s.entries,
                                  s.bytes_used,
                                  s.max_bytes,
                                  s.hits,
                                  s.misses,
                                  s.evictions,
                                  m_impl->completed_decodes.load(std::memory_order_relaxed)};
}

} // namespace core

namespace core {

cstr ImageDecoderBackendName() noexcept {
    return "wuffs";
}

cstr Ktx2DecoderBackendName() noexcept {
    return "builtin";
}

} // namespace core
