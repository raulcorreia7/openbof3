#include "../common/software_state.hpp"
#include "internal.hpp"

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
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareCreateBuffer<internal::BufferRecord>(*m_impl, desc, [has_gl](internal::BufferRecord& rec) {
        if (has_gl) glGenBuffers(1, &rec.gl_id);
    });
}

void Device::DestroyBuffer(BufferHandle h) {
    const auto ph = internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = m_impl->buffers.get(ph)) {
        if (m_impl->has_gl && rec->gl_id != 0) glDeleteBuffers(1, &rec->gl_id);
    }
    (void)m_impl->buffers.destroy(ph);
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareUploadBuffer<internal::BufferRecord>(
        *m_impl, h, data, [has_gl](const internal::BufferRecord& rec, ByteSpan bytes) {
            if (!has_gl || rec.gl_id == 0) return;
            const GLenum target = buffer_target(rec.desc.usage);
            glBindBuffer(target, rec.gl_id);
            glBufferData(target, static_cast<GLsizeiptr>(bytes.size()), bytes.data(), GL_DYNAMIC_DRAW);
        });
}

void Device::BeginUploadBatch() {
    internal::SoftwareBeginUploadBatch(*m_impl);
}

void Device::BeginUploadBatch(CommandListHandle /*cmd*/) {
    internal::SoftwareBeginUploadBatch(*m_impl);
}

bool Device::EndUploadBatch() {
    return internal::SoftwareEndUploadBatch(*m_impl);
}

bool Device::EndUploadBatch(CommandListHandle cmd) {
    return internal::SoftwareEndUploadBatch<internal::CommandListRecord>(*m_impl, cmd);
}

UploadStats Device::GetUploadStats() const noexcept {
    return m_impl->upload_stats;
}

void Device::ResetUploadStats() noexcept {
    m_impl->upload_stats = {};
}

TextureHandle Device::CreateTexture(const TextureDesc& desc) {
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareCreateTexture<internal::TextureRecord>(*m_impl, desc,
                                                                    [has_gl](internal::TextureRecord& rec) {
                                                                        if (has_gl) glGenTextures(1, &rec.gl_id);
                                                                    });
}

void Device::DestroyTexture(TextureHandle h) {
    const auto ph = internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation};
    if (const auto* rec = m_impl->textures.get(ph)) {
        if (m_impl->has_gl && rec->gl_id != 0) glDeleteTextures(1, &rec->gl_id);
    }
    (void)m_impl->textures.destroy(ph);
}

bool Device::Valid(TextureHandle h) const noexcept {
    return m_impl->textures.Alive(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
}

ResourceState Device::TextureState(TextureHandle h) const noexcept {
    const auto* rec =
        m_impl->textures.get(internal::ResourcePool<internal::TextureRecord>::HandleType{h.index, h.generation});
    return rec != nullptr ? rec->state : ResourceState::Undefined;
}

bool Device::UploadPixels(TextureHandle h, TextureFormat format, ByteSpan bytes) {
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareUploadPixels<internal::TextureRecord>(
        *m_impl, h, format, bytes, [has_gl](const internal::TextureRecord& rec, TextureFormat fmt, ByteSpan data) {
            if (!has_gl || rec.gl_id == 0) return;
            glBindTexture(GL_TEXTURE_2D, rec.gl_id);
            glPixelStorei(GL_UNPACK_ALIGNMENT, fmt == TextureFormat::R8Unorm ? 1 : 4);
            const GLint internal_fmt = fmt == TextureFormat::R8Unorm ? GL_R8 : GL_RGBA8;
            const GLenum upload_fmt = fmt == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
            glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, static_cast<GLsizei>(rec.desc.width),
                         static_cast<GLsizei>(rec.desc.height), 0, upload_fmt, GL_UNSIGNED_BYTE, data.data());
        });
}

bool Device::UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region,
                               ByteSpan bytes) {
    const bool has_gl = m_impl->has_gl;
    return internal::SoftwareUploadPixelRegion<internal::TextureRecord>(
        *m_impl, h, format, region, bytes,
        [has_gl](const internal::TextureRecord& rec, TextureFormat fmt, const TextureRegionUpload& reg, ByteSpan data) {
            if (!has_gl || rec.gl_id == 0) return;
            glBindTexture(GL_TEXTURE_2D, rec.gl_id);
            glPixelStorei(GL_UNPACK_ALIGNMENT, fmt == TextureFormat::R8Unorm ? 1 : 4);
            const GLenum upload_fmt = fmt == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
            glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(reg.dst_x), static_cast<GLint>(reg.dst_y),
                            static_cast<GLsizei>(reg.width), static_cast<GLsizei>(reg.height), upload_fmt,
                            GL_UNSIGNED_BYTE, data.data());
        });
}

bool Device::DownloadTextureRgba8(TextureHandle h, std::vector<byte>& out_rgba) {
    return internal::SoftwareDownloadTextureRgba8<internal::TextureRecord>(*m_impl, h, out_rgba);
}

SamplerHandle Device::CreateSampler(const SamplerDesc& desc) {
    return internal::SoftwareCreateSampler<internal::SamplerRecord>(*m_impl, desc);
}

void Device::DestroySampler(SamplerHandle h) {
    internal::SoftwareDestroyHandle(m_impl->samplers, h);
}

bool Device::Valid(SamplerHandle h) const noexcept {
    return m_impl->samplers.Alive(internal::ResourcePool<internal::SamplerRecord>::HandleType{h.index, h.generation});
}

Opt<SamplerDesc> Device::GetSamplerDesc(SamplerHandle h) const noexcept {
    return internal::SoftwareGetSamplerDesc<internal::SamplerRecord>(*m_impl, h);
}

} // namespace rhi
