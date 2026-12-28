#include "../common/software_state.hpp"
#include "internal.hpp"

namespace rhi {

BufferHandle Device::CreateBuffer(const BufferDesc& desc) {
    return internal::SoftwareCreateBuffer<internal::BufferRecord>(*m_impl, desc);
}

void Device::DestroyBuffer(BufferHandle h) {
    internal::SoftwareDestroyHandle(m_impl->buffers, h);
}

bool Device::Valid(BufferHandle h) const noexcept {
    return m_impl->buffers.Alive(internal::ResourcePool<internal::BufferRecord>::HandleType{h.index, h.generation});
}

bool Device::UploadBuffer(BufferHandle h, ByteSpan data) {
    return internal::SoftwareUploadBuffer<internal::BufferRecord>(*m_impl, h, data);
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
    return internal::SoftwareCreateTexture<internal::TextureRecord>(*m_impl, desc);
}

void Device::DestroyTexture(TextureHandle h) {
    internal::SoftwareDestroyHandle(m_impl->textures, h);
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
    return internal::SoftwareUploadPixels<internal::TextureRecord>(*m_impl, h, format, bytes);
}

bool Device::UploadPixelRegion(TextureHandle h, TextureFormat format, const TextureRegionUpload& region,
                               ByteSpan bytes) {
    return internal::SoftwareUploadPixelRegion<internal::TextureRecord>(*m_impl, h, format, region, bytes);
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
