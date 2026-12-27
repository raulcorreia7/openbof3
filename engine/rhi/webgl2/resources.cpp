#include "internal.hpp"

#include <limits>

namespace rhi {

namespace {

GLenum buffer_target(BufferUsage usage) noexcept {
    switch (usage) {
    case BufferUsage::Index:
        return GL_ELEMENT_ARRAY_BUFFER;
    case BufferUsage::Uniform:
        return GL_UNIFORM_BUFFER;
    case BufferUsage::Vertex:
    case BufferUsage::Indirect:
    case BufferUsage::StorageRead:
    case BufferUsage::StorageWrite:
        return GL_ARRAY_BUFFER;
    }
    return GL_ARRAY_BUFFER;
}

} // namespace

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    if (desc.size == 0u) return {};
    if (desc.usage == BufferUsage::Index &&
        ((desc.stride != 2u && desc.stride != 4u) || (desc.size % desc.stride) != 0u)) {
        return {};
    }
    GLuint id = 0;
    if (m_impl->has_gl) {
        glGenBuffers(1, &id);
    }
    const auto raw = m_impl->buffers.Create(detail::BufferRecord{desc, id, {}, 0, false});
    return BufferHandle{raw.index, raw.generation};
}

void Device::DestroyBuffer(BufferHandle h) {
    const auto ph = detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = m_impl->buffers.get(ph)) {
        if (m_impl->has_gl && rec->gl_id != 0) {
            glDeleteBuffers(1, &rec->gl_id);
        }
    }
    (void)m_impl->buffers.destroy(ph);
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    auto* rec = m_impl->buffers.get(detail::ResourcePool<detail::BufferRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || data.size() > rec->desc.size) return false;
    const u64 hash = detail::ContentHash64(data);
    if (rec->has_content && rec->data.size() == data.size() && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->data.assign(data.begin(), data.end());
    rec->content_hash = hash;
    rec->has_content = true;
    if (m_impl->has_gl && rec->gl_id != 0) {
        const GLenum target = buffer_target(rec->desc.usage);
        glBindBuffer(target, rec->gl_id);
        glBufferData(target, static_cast<GLsizeiptr>(data.size()), data.data(), GL_DYNAMIC_DRAW);
    }
    ++m_impl->upload_stats.buffer_uploads;
    m_impl->upload_stats.bytes_uploaded += data.size();
    m_impl->RecordUploadSubmit();
    return true;
}

void Device::BeginUploadBatch() {
    m_impl->upload_batch_active = true;
    m_impl->batch_pending_ops = 0u;
}

bool Device::EndUploadBatch() {
    m_impl->upload_batch_active = false;
    if (m_impl->batch_pending_ops > 0u) {
        ++m_impl->upload_stats.staging_submits;
        m_impl->batch_pending_ops = 0u;
    }
    return true;
}

UploadStats Device::GetUploadStats() const noexcept {
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    m_impl->upload_stats = {};
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    if (desc.width == 0u || desc.height == 0u || desc.width > kDefaultMaxTextureDim ||
        desc.height > kDefaultMaxTextureDim) {
        return {};
    }
    GLuint id = 0;
    if (m_impl->has_gl) {
        glGenTextures(1, &id);
    }
    const auto raw = m_impl->textures.Create(detail::TextureRecord{desc, id, ResourceState::Undefined, {}, 0, false});
    return TextureHandle{raw.index, raw.generation};
}

void Device::DestroyTexture(TextureHandle h) {
    const auto ph = detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = m_impl->textures.get(ph)) {
        if (m_impl->has_gl && rec->gl_id != 0) {
            glDeleteTextures(1, &rec->gl_id);
        }
    }
    (void)m_impl->textures.destroy(ph);
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec =
        m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    auto* rec = m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != format) return false;
    const u32 bytes_per_pixel = format == TextureFormat::R8Unorm ? 1u : 4u;
    const u64 pixels = u64{rec->desc.width} * rec->desc.height;
    if (pixels == 0u || pixels > std::numeric_limits<u32>::max() / bytes_per_pixel) return false;
    const auto expected = static_cast<usize>(pixels * bytes_per_pixel);
    if (bytes.size() != expected) return false;

    const u64 hash = detail::ContentHash64(bytes);
    if (rec->has_content && rec->pixels.size() == expected && rec->content_hash == hash) {
        ++m_impl->upload_stats.uploads_skipped_dedup;
        return true;
    }
    rec->pixels.assign(bytes.begin(), bytes.end());
    rec->content_hash = hash;
    rec->has_content = true;
    if (m_impl->has_gl && rec->gl_id != 0) {
        glBindTexture(GL_TEXTURE_2D, rec->gl_id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, format == TextureFormat::R8Unorm ? 1 : 4);
        const GLint internal_fmt = format == TextureFormat::R8Unorm ? GL_R8 : GL_RGBA8;
        const GLenum upload_fmt = format == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
        glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, static_cast<GLsizei>(rec->desc.width),
                     static_cast<GLsizei>(rec->desc.height), 0, upload_fmt, GL_UNSIGNED_BYTE, bytes.data());
    }
    ++m_impl->upload_stats.texture_uploads;
    m_impl->upload_stats.bytes_uploaded += expected;
    m_impl->RecordUploadSubmit();
    return true;
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    const auto* rec =
        m_impl->textures.get(detail::ResourcePool<detail::TextureRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr || rec->desc.format != TextureFormat::RGBA8Unorm) return false;
    const usize expected = static_cast<usize>(rec->desc.width) * rec->desc.height * 4u;
    if (rec->pixels.size() == expected) {
        out_rgba = rec->pixels;
    } else {
        out_rgba.assign(expected, byte{0});
    }
    return true;
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    const SamplerDesc resolved = detail::ResolveSamplerDesc(desc, Capabilities().supports_anisotropy);
    const auto raw = m_impl->samplers.Create(detail::SamplerRecord{resolved});
    return SamplerHandle{raw.index, raw.generation};
}

void Device::DestroySampler(SamplerHandle h) {
    (void)m_impl->samplers.destroy(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    const auto* rec =
        m_impl->samplers.get(detail::ResourcePool<detail::SamplerRecord>::HandleType{h.index, h.generation});
    if (rec == nullptr) return std::nullopt;
    return rec->desc;
}

} // namespace rhi
