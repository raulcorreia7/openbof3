#include <engine/core/format_adapters.hpp>
#include <engine/core/lru_cache.hpp>

#include "codecs.hpp"

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace engine::core {

namespace {

Expected<AssetPayload, AssetError> decode_csv(ByteSpan raw) {
    auto csv = std::make_shared<DecodedCsv>();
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

Expected<AssetPayload, AssetError> decode_text_passthrough(StrId fmt, ByteSpan raw) {
    AssetPayload out{};
    out.format = fmt;
    out.text.resize(raw.size());
    if (!raw.empty()) std::memcpy(out.text.data(), raw.data(), raw.size());
    return out;
}

template <class Target> void register_standard_adapters_impl(Target& target) {
    target.register_adapter(kFormatPng, &detail::decode_png);
    target.register_adapter(kFormatJpeg, [](ByteSpan raw) { return detail::decode_image_payload(kFormatJpeg, raw); });
    target.register_adapter(kFormatJpg, [](ByteSpan raw) { return detail::decode_image_payload(kFormatJpg, raw); });
    target.register_adapter(kFormatBmp, [](ByteSpan raw) { return detail::decode_image_payload(kFormatBmp, raw); });
    target.register_adapter(kFormatGif, [](ByteSpan raw) { return detail::decode_image_payload(kFormatGif, raw); });
    target.register_adapter(kFormatTga, [](ByteSpan raw) { return detail::decode_image_payload(kFormatTga, raw); });
    target.register_adapter(kFormatWebp, [](ByteSpan raw) { return detail::decode_image_payload(kFormatWebp, raw); });
    target.register_adapter(kFormatQoi, [](ByteSpan raw) { return detail::decode_image_payload(kFormatQoi, raw); });
    target.register_adapter(kFormatImage, [](ByteSpan raw) { return detail::decode_image_payload(kFormatImage, raw); });
    target.register_adapter(kFormatKtx2, &detail::decode_ktx2);
    target.register_adapter(kFormatGltf, &detail::decode_gltf);
    target.register_adapter(kFormatWebm, &detail::decode_webm_container);
    target.register_adapter(kFormatToml, [](ByteSpan raw) { return decode_text_passthrough(kFormatToml, raw); });
    target.register_adapter(kFormatJson, [](ByteSpan raw) { return decode_text_passthrough(kFormatJson, raw); });
    target.register_adapter(kFormatCsv, &decode_csv);
    target.register_adapter(kFormatMd, [](ByteSpan raw) { return detail::decode_markdown(kFormatMd, raw); });
    target.register_adapter(kFormatMarkdown,
                            [](ByteSpan raw) { return detail::decode_markdown(kFormatMarkdown, raw); });
}
} // namespace

void register_standard_format_adapters(FormatAdapterRegistry& registry) {
    register_standard_adapters_impl(registry);
}

void register_standard_format_adapters(AssetStore& store) {
    register_standard_adapters_impl(store);
}

struct AsyncTextureDecoder::Impl {
    JobSystem& jobs;
    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    BoundedLruCache<StrId, std::shared_ptr<const DecodedImage>> cache;
    ankerl::unordered_dense::set<StrId> in_flight;
    u64 active_jobs = 0u;
    std::atomic<u64> completed_decodes{0u};

    Impl(JobSystem& js, usize max_entries, usize max_bytes) : jobs(js), cache(max_entries, max_bytes) {}
};

AsyncTextureDecoder::AsyncTextureDecoder(JobSystem& jobs, usize max_entries, usize max_bytes)
    : impl_(std::make_unique<Impl>(jobs, max_entries, max_bytes)) {}

AsyncTextureDecoder::~AsyncTextureDecoder() {
    wait_all();
}

bool AsyncTextureDecoder::prefetch_png(StrId asset_id, std::vector<byte> encoded_png) {
    if (encoded_png.empty()) return false;
    {
        std::scoped_lock lock(impl_->mtx);
        if (impl_->cache.contains(asset_id) || impl_->in_flight.contains(asset_id)) {
            return false;
        }
        impl_->in_flight.insert(asset_id);
        ++impl_->active_jobs;
    }

    auto shared_bytes = std::make_shared<std::vector<byte>>(std::move(encoded_png));
    Impl* impl = impl_.get();
    impl->jobs.submit_async([impl, asset_id, shared_bytes = std::move(shared_bytes)](u32) {
        std::shared_ptr<const DecodedImage> decoded_img;
        auto decoded = detail::decode_png(ByteSpan{shared_bytes->data(), shared_bytes->size()});
        if (decoded && decoded->custom) {
            decoded_img = std::static_pointer_cast<const DecodedImage>(decoded->custom);
        }

        {
            std::scoped_lock lock(impl->mtx);
            impl->in_flight.erase(asset_id);
            if (decoded_img) {
                const usize cost = decoded_img->rgba8.size() + sizeof(DecodedImage);
                (void)impl->cache.put(asset_id, std::move(decoded_img), cost);
                impl->completed_decodes.fetch_add(1u, std::memory_order_relaxed);
            }
            --impl->active_jobs;
            impl->cv.notify_all();
        }
    });
    return true;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::try_get(StrId asset_id) {
    std::scoped_lock lock(impl_->mtx);
    auto* found = impl_->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

std::shared_ptr<const DecodedImage> AsyncTextureDecoder::wait_for(StrId asset_id) {
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this, asset_id] { return !impl_->in_flight.contains(asset_id); });
    auto* found = impl_->cache.find(asset_id);
    return found != nullptr ? *found : nullptr;
}

bool AsyncTextureDecoder::invalidate(StrId asset_id) {
    std::scoped_lock lock(impl_->mtx);
    return impl_->cache.erase(asset_id);
}

void AsyncTextureDecoder::clear() {
    wait_all();
    std::scoped_lock lock(impl_->mtx);
    impl_->cache.clear();
}

void AsyncTextureDecoder::wait_all() {
    if (!impl_) return;
    std::unique_lock lock(impl_->mtx);
    impl_->cv.wait(lock, [this] { return impl_->active_jobs == 0u; });
}

AsyncTextureCacheStats AsyncTextureDecoder::stats() const {
    std::scoped_lock lock(impl_->mtx);
    const LruCacheStats s = impl_->cache.stats();
    return AsyncTextureCacheStats{s.entries,
                                  s.bytes_used,
                                  s.max_bytes,
                                  s.hits,
                                  s.misses,
                                  s.evictions,
                                  impl_->completed_decodes.load(std::memory_order_relaxed)};
}

} // namespace engine::core

namespace engine::media {

cstr image_decoder_backend_name() noexcept {
    return "wuffs";
}

cstr mesh_decoder_backend_name() noexcept {
    return "cgltf";
}

cstr ktx2_decoder_backend_name() noexcept {
    return "builtin";
}

} // namespace engine::media
