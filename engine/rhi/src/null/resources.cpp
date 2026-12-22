#include <engine/base/hash.hpp>

#include "internal.hpp"

#include <limits>

namespace rhi {

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    if (desc.size == 0u) return {};
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != 2u && desc.stride != 4u) || (desc.size % desc.stride) != 0u)) {
        return {};
    }
    const auto raw = impl_->buffers.create(detail::BufferRecord{desc, {}});
    return BufferHandle{raw.index, raw.generation};
}

void Device::destroy_buffer(BufferHandle h) {
    (void)impl_->buffers.destroy(core::PoolArena<detail::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<detail::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    auto* rec = impl_->buffers.get(core::PoolArena<detail::BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = core::fnv1a64(data);
    if (rec->has_content && rec->data.size() == data.size() && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->data.assign(data.begin(), data.end());
    rec->content_hash = hash;
    rec->has_content = true;
    ++impl_->upload_stats.buffer_uploads;
    impl_->upload_stats.bytes_uploaded += data.size();
    impl_->record_upload_submit();
    return true;
}

void Device::begin_upload_batch() {
    impl_->upload_batch_active = true;
    impl_->batch_pending_ops = 0u;
}

bool Device::end_upload_batch() {
    impl_->upload_batch_active = false;
    if (impl_->batch_pending_ops > 0u) {
        ++impl_->upload_stats.staging_submits;
        impl_->batch_pending_ops = 0u;
    }
    return true;
}

UploadStats Device::upload_stats() const noexcept {
    return impl_->upload_stats;
}

void Device::reset_upload_stats() noexcept {
    impl_->upload_stats = {};
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    const auto raw = impl_->textures.create(detail::TextureRecord{desc, ResourceState::Undefined, {}});
    return TextureHandle{raw.index, raw.generation};
}

void Device::destroy_texture(TextureHandle h) {
    (void)impl_->textures.destroy(core::PoolArena<detail::TextureRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<detail::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<detail::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    auto* rec = impl_->textures.get(core::PoolArena<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = core::fnv1a64(bytes);
    if (rec->has_content && rec->pixels.size() == expected && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    ++impl_->upload_stats.texture_uploads;
    impl_->upload_stats.bytes_uploaded += expected;
    impl_->record_upload_submit();
    return true;
}

bool Device::download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    const auto* rec = impl_->textures.get(core::PoolArena<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * 4u;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

SamplerHandle Device::create_sampler(const SamplerDesc& desc) {
    const auto raw = impl_->samplers.create(detail::SamplerRecord{desc});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::destroy_sampler(SamplerHandle h) {
    (void)impl_->samplers.destroy(core::PoolArena<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::valid(SamplerHandle h) const noexcept {
    return impl_->samplers.alive(core::PoolArena<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

} // namespace rhi
