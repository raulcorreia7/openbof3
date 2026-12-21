// bgfx buffer/texture resources, coalesced uploads, and offscreen readback.
#include <engine/rhi/rhi.hpp>
#include <foundation/base/hash.hpp>

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace engine::rhi {

using namespace bgfx_detail;
using detail::fnv_mix_u64;

namespace {

[[nodiscard]] bgfx::TextureFormat::Enum to_bgfx_texture_format(TextureFormat fmt) noexcept {
    switch (fmt) {
    case TextureFormat::RGBA8Unorm:
        return bgfx::TextureFormat::RGBA8;
    case TextureFormat::RGBA16Float:
        return bgfx::TextureFormat::RGBA16F;
    case TextureFormat::D32Float:
        return bgfx::TextureFormat::D32F;
    case TextureFormat::R32Uint:
        return bgfx::TextureFormat::R32U;
    case TextureFormat::BGRA8Unorm:
        return bgfx::TextureFormat::BGRA8;
    case TextureFormat::R8Unorm:
        return bgfx::TextureFormat::R8;
    }
    return bgfx::TextureFormat::RGBA8;
}

[[nodiscard]] constexpr bool is_rgba8_transfer_format(TextureFormat fmt) noexcept {
    return fmt == TextureFormat::RGBA8Unorm;
}

[[nodiscard]] constexpr i32 signed_frame_delta(u32 target, u32 current) noexcept {
    return static_cast<i32>(target - current);
}

[[nodiscard]] constexpr bool frame_counter_reached(u32 current, u32 target) noexcept {
    return signed_frame_delta(target, current) <= 0;
}

static_assert(!frame_counter_reached(0xffffffffu, 1u));
static_assert(frame_counter_reached(1u, 0xffffffffu));
static_assert(frame_counter_reached(0u, 0u));

[[nodiscard]] bgfx::VertexLayout make_byte_stride_layout(u32 stride) noexcept {
    const u32 safe_stride = std::clamp<u32>(stride == 0u ? 4u : stride, 1u, 65535u);
    bgfx::VertexLayout layout;
    layout.begin(bgfx::RendererType::Vulkan);
    if (safe_stride >= 4u) {
        layout.add(bgfx::Attrib::Position, 4u, bgfx::AttribType::Uint8);
        skip_layout_bytes(layout, safe_stride - 4u);
    } else {
        layout.add(bgfx::Attrib::Position, static_cast<u8>(safe_stride), bgfx::AttribType::Uint8);
    }
    layout.end();
    return layout;
}

} // namespace

namespace bgfx_detail {

void invalidate_buffer_content(BufferRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

void invalidate_texture_content(TextureRecord& rec) noexcept {
    rec.has_content = false;
    rec.content_hash = 0u;
    rec.content_size = 0u;
}

} // namespace bgfx_detail

bgfx::TextureHandle Device::Impl::acquire_upload_staging(u32 w, u32 h, bgfx::TextureFormat::Enum fmt) {
    for (UploadStagingTexture& entry : upload_staging_pool) {
        if (!entry.used_this_frame && bgfx::isValid(entry.tex) && entry.width == w && entry.height == h &&
            entry.fmt == fmt) {
            entry.used_this_frame = true;
            return entry.tex;
        }
    }
    const bgfx::TextureHandle tex =
        bgfx::createTexture2D(static_cast<u16>(w), static_cast<u16>(h), false, 1u, fmt,
                              BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    if (!bgfx::isValid(tex)) return BGFX_INVALID_HANDLE;
    upload_staging_pool.push_back(UploadStagingTexture{tex, w, h, fmt, true});
    return tex;
}

void Device::Impl::release_frame_upload_staging() {
    std::ranges::partition(upload_staging_pool,
                           [](const UploadStagingTexture& entry) noexcept { return entry.used_this_frame; });
    usize write = 0u;
    for (UploadStagingTexture& entry : upload_staging_pool) {
        if (write < kMaxRetainedUploadStaging && bgfx::isValid(entry.tex)) {
            entry.used_this_frame = false;
            upload_staging_pool[write++] = entry;
        } else if (bgfx::isValid(entry.tex)) {
            bgfx::destroy(entry.tex);
        }
    }
    upload_staging_pool.resize(write);
}

u32 Device::Impl::pump_frame() {
    const u32 cur_frame = bgfx::frame();
    pending_upload_frame = false;
    release_frame_upload_staging();
    return cur_frame;
}

void Device::Impl::invalidate_pending_upload_content() noexcept {
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            if (auto* rec =
                    buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation})) {
                invalidate_buffer_content(*rec);
            }
        } else {
            if (auto* rec =
                    textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation})) {
                invalidate_texture_content(*rec);
            }
        }
    }
}

bool Device::Impl::ensure_readback_texture(u32 w, u32 h, bgfx::TextureFormat::Enum fmt) {
    if (bgfx::isValid(readback_tex) && readback_w == w && readback_h == h && readback_fmt == fmt) {
        return true;
    }
    if (bgfx::isValid(readback_tex)) {
        bgfx::destroy(readback_tex);
        readback_tex = BGFX_INVALID_HANDLE;
    }
    readback_tex = bgfx::createTexture2D(static_cast<u16>(w), static_cast<u16>(h), false, 1u, fmt,
                                         BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK | BGFX_SAMPLER_POINT);
    if (!bgfx::isValid(readback_tex)) return false;
    readback_w = w;
    readback_h = h;
    readback_fmt = fmt;
    return true;
}

void Device::Impl::invalidate_framebuffers_for(bgfx::TextureHandle tex) noexcept {
    if (!bgfx::isValid(tex)) return;
    for (auto it = fb_cache.begin(); it != fb_cache.end();) {
        const u64 key = it->first;
        const u16 c_idx = static_cast<u16>(key & 0xFFFFu);
        const u16 d_idx = static_cast<u16>((key >> 16u) & 0xFFFFu);
        if (c_idx == tex.idx || d_idx == tex.idx) {
            if (bgfx::isValid(it->second)) bgfx::destroy(it->second);
            it = fb_cache.erase(it);
        } else {
            ++it;
        }
    }
}

bgfx::FrameBufferHandle Device::Impl::get_or_create_fb(bgfx::TextureHandle color, bgfx::TextureHandle depth) {
    if (!bgfx::isValid(color)) return BGFX_INVALID_HANDLE;
    const u64 key = static_cast<u64>(color.idx) |
                    (static_cast<u64>(bgfx::isValid(depth) ? depth.idx : bgfx::kInvalidHandle) << 16u);
    if (const auto it = fb_cache.find(key); it != fb_cache.end()) {
        return it->second;
    }
    std::array<bgfx::TextureHandle, 2> attachments{color, depth};
    const u8 count = bgfx::isValid(depth) ? 2u : 1u;
    const bgfx::FrameBufferHandle fbh = bgfx::createFrameBuffer(count, attachments.data(), false);
    if (bgfx::isValid(fbh)) {
        fb_cache.emplace(key, fbh);
    }
    return fbh;
}

bool Device::Impl::flush_uploads() {
    if (pending_uploads.empty()) return true;
    if (!bgfx_inited) {
        invalidate_pending_upload_content();
        pending_uploads.clear();
        return false;
    }

    bool any_submitted = false;
    bool all_ok = true;
    for (const PendingUpload& op : pending_uploads) {
        if (!op.is_texture) {
            auto* rec = buffers.get(core::PoolArena<BufferRecord>::HandleType{op.buffer.index, op.buffer.generation});
            if (rec == nullptr || op.payload.empty()) continue;
            const bool has_dvb = bgfx::isValid(rec->dvb);
            const bool has_dib = !has_dvb && bgfx::isValid(rec->dib);
            if (!has_dvb && !has_dib) {
                invalidate_buffer_content(*rec);
                all_ok = false;
                continue;
            }
            const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
            if (has_dvb) {
                bgfx::update(rec->dvb, 0u, mem);
            } else {
                bgfx::update(rec->dib, 0u, mem);
            }
            ++upload_stats.buffer_uploads;
            upload_stats.bytes_uploaded += op.payload.size();
            any_submitted = true;
        } else {
            auto* rec =
                textures.get(core::PoolArena<TextureRecord>::HandleType{op.texture.index, op.texture.generation});
            if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || op.payload.empty()) continue;
            if (!rec->desc.render_target) {
                const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
                bgfx::updateTexture2D(rec->gpu_tex, 0u, 0u, 0u, 0u, static_cast<u16>(rec->desc.width),
                                      static_cast<u16>(rec->desc.height), mem);
            } else {
                const auto fmt = to_bgfx_texture_format(rec->desc.format);
                const bgfx::TextureHandle staging = acquire_upload_staging(rec->desc.width, rec->desc.height, fmt);
                if (!bgfx::isValid(staging)) {
                    invalidate_texture_content(*rec);
                    all_ok = false;
                    continue;
                }
                const bgfx::Memory* mem = bgfx::copy(op.payload.data(), static_cast<u32>(op.payload.size()));
                bgfx::updateTexture2D(staging, 0u, 0u, 0u, 0u, static_cast<u16>(rec->desc.width),
                                      static_cast<u16>(rec->desc.height), mem);
                bgfx::TextureRegion dst_reg{};
                dst_reg.init(rec->gpu_tex, 0u, 0u, static_cast<u16>(rec->desc.width),
                             static_cast<u16>(rec->desc.height));
                bgfx::TextureRegion src_reg{};
                src_reg.init(staging, 0u, 0u, static_cast<u16>(rec->desc.width), static_cast<u16>(rec->desc.height));
                bgfx::blit(kUploadBlitView, dst_reg, src_reg);
                pending_upload_frame = true;
            }
            ++upload_stats.texture_uploads;
            upload_stats.bytes_uploaded += op.payload.size();
            any_submitted = true;
        }
    }
    if (any_submitted) {
        ++upload_stats.staging_submits;
    }
    pending_uploads.clear();
    return all_ok;
}

BufferHandle Device::create_buffer(const BufferDesc& desc) {
    if (!impl_->bgfx_inited || desc.size == 0u || desc.size > std::numeric_limits<u32>::max()) {
        return {};
    }
    bgfx::DynamicVertexBufferHandle dvb = BGFX_INVALID_HANDLE;
    bgfx::DynamicIndexBufferHandle dib = BGFX_INVALID_HANDLE;
    if (desc.usage == BufferUsage::Index) {
        if ((desc.stride != 2u && desc.stride != 4u) || (desc.size % desc.stride) != 0u) {
            return {};
        }
        const u16 flags =
            desc.stride == 4u ? (BGFX_BUFFER_ALLOW_RESIZE | BGFX_BUFFER_INDEX32) : BGFX_BUFFER_ALLOW_RESIZE;
        const u32 count = static_cast<u32>(desc.size / desc.stride);
        dib = bgfx::createDynamicIndexBuffer(std::max<u32>(1u, count), flags);
        if (!bgfx::isValid(dib)) return {};
    } else {
        const bgfx::VertexLayout layout = make_byte_stride_layout(desc.stride);
        const u32 stride = std::max<u32>(1u, layout.getStride());
        const u32 num_verts = static_cast<u32>((desc.size + stride - 1u) / stride);
        dvb = bgfx::createDynamicVertexBuffer(std::max<u32>(1u, num_verts), layout, BGFX_BUFFER_ALLOW_RESIZE);
        if (!bgfx::isValid(dvb)) return {};
    }

    const usize idx = impl_->live_buffers.size();
    const auto raw = impl_->buffers.create(BufferRecord{desc, dvb, dib, idx});
    const BufferHandle h{raw.index, raw.generation};
    impl_->live_buffers.push_back(h);
    return h;
}

void Device::destroy_buffer(BufferHandle h) {
    const auto raw = core::PoolArena<BufferRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->buffers.get(raw)) {
        if (impl_->bgfx_inited) {
            if (bgfx::isValid(rec->dvb)) {
                bgfx::destroy(rec->dvb);
                rec->dvb = BGFX_INVALID_HANDLE;
            }
            if (bgfx::isValid(rec->dib)) {
                bgfx::destroy(rec->dib);
                rec->dib = BGFX_INVALID_HANDLE;
            }
        }
        const usize idx = rec->live_idx;
        if (idx < impl_->live_buffers.size()) {
            const BufferHandle last = impl_->live_buffers.back();
            impl_->live_buffers[idx] = last;
            impl_->live_buffers.pop_back();
            if (idx < impl_->live_buffers.size()) {
                if (auto* moved =
                        impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->buffers.destroy(raw);
}

bool Device::valid(BufferHandle h) const noexcept {
    return impl_->buffers.alive(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::upload_buffer(BufferHandle h, ByteSpan data) {
    if (!impl_->bgfx_inited || data.empty()) return false;
    auto* rec = impl_->buffers.get(core::PoolArena<BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    if (!bgfx::isValid(rec->dvb) && !bgfx::isValid(rec->dib)) return false;

    const u64 hash = foundation::base::fnv1a64(data);
    if (rec->has_content && rec->content_size == data.size() && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    rec->content_hash = hash;
    rec->content_size = data.size();
    rec->has_content = true;

    PendingUpload op{};
    op.is_texture = false;
    op.buffer = h;
    op.payload.assign(data.begin(), data.end());
    impl_->pending_uploads.push_back(std::move(op));
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

void Device::begin_upload_batch() {
    impl_->upload_batch_active = true;
}

bool Device::end_upload_batch() {
    impl_->upload_batch_active = false;
    return impl_->flush_uploads();
}

UploadStats Device::upload_stats() const noexcept {
    return impl_->upload_stats;
}

void Device::reset_upload_stats() noexcept {
    impl_->upload_stats = {};
}

TextureHandle Device::create_texture(const TextureDesc& desc) {
    if (!impl_->bgfx_inited || desc.width == 0u || desc.height == 0u || desc.width > 65535u || desc.height > 65535u) {
        return {};
    }
    const bgfx::TextureFormat::Enum fmt = to_bgfx_texture_format(desc.format);
    u64 flags = BGFX_TEXTURE_NONE;
    if (desc.format == TextureFormat::D32Float) {
        flags = BGFX_TEXTURE_RT_WRITE_ONLY;
    } else if (desc.render_target) {
        flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_BLIT_DST;
    }

    const bool has_mips = desc.mip_levels > 1u;
    const bgfx::TextureHandle tex =
        bgfx::createTexture2D(static_cast<u16>(desc.width), static_cast<u16>(desc.height), has_mips, 1u, fmt, flags);
    if (!bgfx::isValid(tex)) return {};

    const usize idx = impl_->live_textures.size();
    const auto raw =
        impl_->textures.create(TextureRecord{desc, ResourceState::Undefined, tex, BGFX_INVALID_HANDLE, true, idx});
    const TextureHandle h{raw.index, raw.generation};
    impl_->live_textures.push_back(h);
    return h;
}

void Device::destroy_texture(TextureHandle h) {
    const auto raw = core::PoolArena<TextureRecord>::HandleType{h.index, h.generation};
    if (auto* rec = impl_->textures.get(raw)) {
        if (impl_->bgfx_inited && rec->owns_gpu_tex && bgfx::isValid(rec->gpu_tex)) {
            impl_->invalidate_framebuffers_for(rec->gpu_tex);
            bgfx::destroy(rec->gpu_tex);
            rec->gpu_tex = BGFX_INVALID_HANDLE;
        }
        if (rec->owns_gpu_tex && rec->live_idx < impl_->live_textures.size()) {
            const usize idx = rec->live_idx;
            const TextureHandle last = impl_->live_textures.back();
            impl_->live_textures[idx] = last;
            impl_->live_textures.pop_back();
            if (idx < impl_->live_textures.size()) {
                if (auto* moved =
                        impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{last.index, last.generation})) {
                    moved->live_idx = idx;
                }
            }
        }
    }
    (void)impl_->textures.destroy(raw);
}

bool Device::valid(TextureHandle h) const noexcept {
    return impl_->textures.alive(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::texture_state(TextureHandle h) const noexcept {
    const auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::upload_pixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    if (!impl_->bgfx_inited) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = foundation::base::fnv1a64(bytes);
    if (rec->has_content && rec->content_size == expected && rec->content_hash == hash) {
        ++impl_->upload_stats.uploads_skipped_dedup;
        return true;
    }

    rec->content_hash = hash;
    rec->content_size = expected;
    rec->has_content = true;

    PendingUpload op{};
    op.is_texture = true;
    op.texture = h;
    op.payload.assign(bytes.begin(), bytes.end());
    impl_->pending_uploads.push_back(std::move(op));
    if (impl_->upload_batch_active) return true;
    return impl_->flush_uploads();
}

bool Device::download_texture_rgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    if (!impl_->bgfx_inited) return false;
    auto* rec = impl_->textures.get(core::PoolArena<TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || !bgfx::isValid(rec->gpu_tex) || !is_rgba8_transfer_format(rec->desc.format)) return false;
    const u64 pixel_count = static_cast<u64>(rec->desc.width) * static_cast<u64>(rec->desc.height);
    if (pixel_count == 0u || pixel_count > std::numeric_limits<u32>::max() / 4u) return false;
    const auto byte_size = static_cast<usize>(pixel_count * 4u);

    const auto fmt = to_bgfx_texture_format(rec->desc.format);
    if (!impl_->ensure_readback_texture(rec->desc.width, rec->desc.height, fmt)) return false;

    if (impl_->pending_upload_frame) {
        (void)impl_->pump_frame();
    }

    bgfx::TextureRegion dst_reg{};
    dst_reg.init(impl_->readback_tex, 0u, 0u, static_cast<u16>(rec->desc.width), static_cast<u16>(rec->desc.height));
    bgfx::TextureRegion src_reg{};
    src_reg.init(rec->gpu_tex, 0u, 0u, static_cast<u16>(rec->desc.width), static_cast<u16>(rec->desc.height));
    bgfx::blit(impl_->readback_view, dst_reg, src_reg);

    // bgfx owns the write until the reported frame, even across a counter wrap.
    out_rgba.resize(byte_size);
    const u32 ready = bgfx::read(dst_reg, out_rgba.data());
    while (!frame_counter_reached(impl_->pump_frame(), ready)) {
    }
    return true;
}

} // namespace engine::rhi
