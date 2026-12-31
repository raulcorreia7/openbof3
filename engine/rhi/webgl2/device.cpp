// Emscripten WebGL2 Render Hardware Interface (RHI) backend.
// Uses real WebGL2 when a browser #canvas is present and degrades cleanly to
// deterministic state tracking when running headless under Node.js.
#include "../common/software_state.hpp"

#include <GLES3/gl3.h>
#include <emscripten/html5.h>

namespace rhi::internal {

namespace {

[[nodiscard]] DeviceCapabilities WebGL2Capabilities() noexcept {
    DeviceCapabilities caps{};
    caps.max_fragment_samplers = kSoftwareMaxFragmentSamplers;
    caps.max_vertex_uniform_slots = kSoftwareMaxUniformSlots;
    caps.max_fragment_uniform_slots = kSoftwareMaxUniformSlots;
    caps.max_uniform_slot_bytes = kSoftwareMaxUniformBytes;
    caps.supports_instanced_draw = true;
    caps.supports_negative_vertex_offset = false;
    caps.supports_r8_textures = true;
    caps.supports_hdr_float = false;
    caps.supports_r11g11b10_float = false;
    caps.supports_compute = false;
    caps.supports_depth_mrt = false;
    caps.supports_msaa_4x = false;
    caps.is_constrained_backend = true;
    caps.supports_async_compute = false;
    caps.supports_d32_float = false;
    caps.supports_d24_unorm = true;
    caps.preferred_depth_format = TextureFormat::D24Unorm;
    return caps;
}

[[nodiscard]] StrView WebGL2DriverName(const SoftwareDeviceState& impl) noexcept {
    return impl.has_gl ? "webgl2" : "webgl2-headless";
}

constexpr const char* kWebGl2VertexShader = R"glsl(#version 300 es
precision highp float;
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec4 a_color;
out vec4 v_color;
void main() {
    v_color = a_color;
    gl_Position = vec4(a_pos, 1.0);
}
)glsl";

constexpr const char* kWebGl2FragmentShader = R"glsl(#version 300 es
precision mediump float;
in vec4 v_color;
out vec4 o_color;
void main() {
    o_color = v_color;
}
)glsl";

[[nodiscard]] GLuint CompileWebGl2Shader(GLenum type, const char* src) noexcept {
    const GLuint sh = glCreateShader(type);
    if (sh == 0u) return 0u;
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        glDeleteShader(sh);
        return 0u;
    }
    return sh;
}

[[nodiscard]] GLuint CreateWebGl2DefaultProgram() noexcept {
    const GLuint vs = CompileWebGl2Shader(GL_VERTEX_SHADER, kWebGl2VertexShader);
    const GLuint fs = CompileWebGl2Shader(GL_FRAGMENT_SHADER, kWebGl2FragmentShader);
    if (vs == 0u || fs == 0u) {
        if (vs != 0u) glDeleteShader(vs);
        if (fs != 0u) glDeleteShader(fs);
        return 0u;
    }
    const GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (linked == 0) {
        glDeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void WebGL2InitContext(SoftwareDeviceState& impl) {
    EmscriptenWebGLContextAttributes attrs{};
    emscripten_webgl_init_context_attributes(&attrs);
    attrs.majorVersion = 2;
    attrs.minorVersion = 0;
    attrs.depth = EM_TRUE;
    attrs.alpha = EM_FALSE;
    attrs.antialias = EM_FALSE;
    attrs.preserveDrawingBuffer = EM_FALSE;

    const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE ctx = emscripten_webgl_create_context("#canvas", &attrs);
    if (ctx > 0 && emscripten_webgl_make_context_current(ctx) == EMSCRIPTEN_RESULT_SUCCESS) {
        impl.gl_ctx = static_cast<isize>(ctx);
        impl.has_gl = true;
        GLuint vao = 0u;
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        impl.gl_vao = vao;
        impl.gl_program = CreateWebGl2DefaultProgram();
        if (impl.gl_program != 0u) glUseProgram(impl.gl_program);
    }
}

void WebGL2DestroyContext(SoftwareDeviceState& impl) noexcept {
    if (impl.has_gl && impl.gl_ctx > 0) {
        if (impl.gl_program != 0u) {
            glDeleteProgram(impl.gl_program);
            impl.gl_program = 0u;
        }
        if (impl.gl_vao != 0u) {
            const GLuint vao = impl.gl_vao;
            glDeleteVertexArrays(1, &vao);
            impl.gl_vao = 0u;
        }
        emscripten_webgl_destroy_context(static_cast<EMSCRIPTEN_WEBGL_CONTEXT_HANDLE>(impl.gl_ctx));
        impl.gl_ctx = 0;
        impl.has_gl = false;
    }
}

[[nodiscard]] GLenum BufferTarget(BufferUsage usage) noexcept {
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

[[nodiscard]] GLint VertexFormatComponents(VertexFormat fmt) noexcept {
    switch (fmt) {
    case VertexFormat::Float2:
        return 2;
    case VertexFormat::Float3:
        return 3;
    case VertexFormat::Float4:
        return 4;
    }
    return 2;
}

void WebGL2CreateBuffer(SoftwareDeviceState& impl, BufferRecord& rec) {
    if (!impl.has_gl) return;
    GLuint id = 0u;
    glGenBuffers(1, &id);
    rec.gl_id = id;
}

void WebGL2DestroyBuffer(SoftwareDeviceState& impl, const BufferRecord& rec) noexcept {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    const GLuint id = rec.gl_id;
    glDeleteBuffers(1, &id);
}

void WebGL2UploadBuffer(SoftwareDeviceState& impl, const BufferRecord& rec, ByteSpan bytes) {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    const GLenum target = BufferTarget(rec.desc.usage);
    glBindBuffer(target, rec.gl_id);
    glBufferData(target, static_cast<GLsizeiptr>(bytes.size()), bytes.data(), GL_DYNAMIC_DRAW);
}

void WebGL2CreateTexture(SoftwareDeviceState& impl, TextureRecord& rec) {
    if (!impl.has_gl) return;
    GLuint id = 0u;
    glGenTextures(1, &id);
    rec.gl_id = id;
}

void WebGL2DestroyTexture(SoftwareDeviceState& impl, const TextureRecord& rec) noexcept {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    const GLuint id = rec.gl_id;
    glDeleteTextures(1, &id);
}

void WebGL2UploadPixels(SoftwareDeviceState& impl, const TextureRecord& rec, TextureFormat fmt, ByteSpan data) {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    glBindTexture(GL_TEXTURE_2D, rec.gl_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, fmt == TextureFormat::R8Unorm ? 1 : 4);
    const GLint internal_fmt = fmt == TextureFormat::R8Unorm ? GL_R8 : GL_RGBA8;
    const GLenum upload_fmt = fmt == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
    glTexImage2D(GL_TEXTURE_2D, 0, internal_fmt, static_cast<GLsizei>(rec.desc.width),
                 static_cast<GLsizei>(rec.desc.height), 0, upload_fmt, GL_UNSIGNED_BYTE, data.data());
}

void WebGL2UploadPixelRegion(SoftwareDeviceState& impl, const TextureRecord& rec, TextureFormat fmt,
                             const TextureRegionUpload& reg, ByteSpan data) {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    glBindTexture(GL_TEXTURE_2D, rec.gl_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, fmt == TextureFormat::R8Unorm ? 1 : 4);
    const GLenum upload_fmt = fmt == TextureFormat::R8Unorm ? GL_RED : GL_RGBA;
    glTexSubImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(reg.dst_x), static_cast<GLint>(reg.dst_y),
                    static_cast<GLsizei>(reg.width), static_cast<GLsizei>(reg.height), upload_fmt, GL_UNSIGNED_BYTE,
                    data.data());
}

void WebGL2BeginPass(SoftwareDeviceState& impl, const RenderPassDesc& rp) {
    if (!impl.has_gl || (!rp.clear_color && !rp.clear_depth)) return;
    GLbitfield mask = 0;
    if (rp.clear_color) {
        glClearColor(rp.clear_value.x, rp.clear_value.y, rp.clear_value.z, rp.clear_value.w);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (rp.clear_depth) {
        glClearDepthf(rp.clear_depth_value);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    glClear(mask);
}

void WebGL2SetViewport(SoftwareDeviceState& impl, const Viewport& vp) noexcept {
    if (!impl.has_gl) return;
    glViewport(static_cast<GLint>(vp.x), static_cast<GLint>(vp.y), static_cast<GLsizei>(vp.width),
               static_cast<GLsizei>(vp.height));
}

void WebGL2SetScissor(SoftwareDeviceState& impl, const ScissorRect& sc) noexcept {
    if (!impl.has_gl) return;
    glEnable(GL_SCISSOR_TEST);
    glScissor(sc.x, sc.y, static_cast<GLsizei>(sc.width), static_cast<GLsizei>(sc.height));
}

void WebGL2BindPipeline(SoftwareDeviceState& impl, const PipelineRecord& rec) noexcept {
    if (!impl.has_gl) return;
    if (impl.gl_vao != 0u) glBindVertexArray(impl.gl_vao);
    if (impl.gl_program != 0u) glUseProgram(impl.gl_program);
    if (!rec.enable_blend) {
        glDisable(GL_BLEND);
        return;
    }
    glEnable(GL_BLEND);
    switch (rec.blend_state) {
    case BlendState::Alpha:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendState::PremultipliedAlpha:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendState::Additive:
    case BlendState::QuarterAdditive:
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
        break;
    case BlendState::Subtractive:
        glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
        break;
    }
}

void WebGL2BindVertexBuffer(SoftwareDeviceState& impl, const CommandListRecord& cl, const BufferRecord& rec, u32 slot,
                            u32 offset) noexcept {
    if (!impl.has_gl || rec.gl_id == 0u) return;
    const auto* pso = impl.pipelines.get(
        ResourcePool<PipelineRecord>::HandleType{cl.bound_pipeline.index, cl.bound_pipeline.generation});
    if (pso == nullptr) return;
    const u32 stride = slot == 0u ? pso->vertex_stride : pso->instance_stride;
    if (stride == 0u) return;
    glBindBuffer(GL_ARRAY_BUFFER, rec.gl_id);
    for (const VertexAttributeDesc& attr : pso->vertex_attributes) {
        if (attr.buffer_slot != slot) continue;
        glEnableVertexAttribArray(attr.location);
        const auto byte_off = static_cast<uptr>(offset) + static_cast<uptr>(attr.offset);
        glVertexAttribPointer(attr.location, VertexFormatComponents(attr.format), GL_FLOAT, GL_FALSE,
                              static_cast<GLsizei>(stride), reinterpret_cast<const void*>(byte_off));
        const GLuint divisor = (attr.instanced || slot > 0u) ? 1u : 0u;
        glVertexAttribDivisor(attr.location, divisor);
    }
}

void WebGL2BindIndexBuffer(SoftwareDeviceState& impl, const BufferRecord& rec) noexcept {
    if (impl.has_gl && rec.gl_id != 0u) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, rec.gl_id);
}

void WebGL2Draw(SoftwareDeviceState& impl, u32 vertex_count, u32 instance_count) noexcept {
    if (impl.has_gl) {
        glDrawArraysInstanced(GL_TRIANGLES, 0, static_cast<GLsizei>(vertex_count),
                              static_cast<GLsizei>(instance_count));
    }
}

void WebGL2DrawIndexed(SoftwareDeviceState& impl, const CommandListRecord& cl, const BufferRecord& ib, u32 index_count,
                       u32 instance_count, u32 first_index) noexcept {
    if (!impl.has_gl) return;
    const GLenum gl_type = cl.bound_ib_format == IndexFormat::Uint16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
    const auto byte_off = static_cast<uptr>(cl.bound_ib_offset) + static_cast<uptr>(first_index) * ib.desc.stride;
    glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(index_count), gl_type,
                            reinterpret_cast<const void*>(byte_off), static_cast<GLsizei>(instance_count));
}

void WebGL2Submit(SoftwareDeviceState& impl) noexcept {
    if (impl.has_gl) glFlush();
}

} // namespace

const SoftwareBackendHooks& GetSoftwareBackendHooks() noexcept {
    static constexpr SoftwareBackendHooks kHooks{
        .backend = RHIBackendKind::WebGL2,
        .capabilities = &WebGL2Capabilities,
        .driver_name = &WebGL2DriverName,
        .init_context = &WebGL2InitContext,
        .destroy_context = &WebGL2DestroyContext,
        .on_create_buffer = &WebGL2CreateBuffer,
        .on_destroy_buffer = &WebGL2DestroyBuffer,
        .on_upload_buffer = &WebGL2UploadBuffer,
        .on_create_texture = &WebGL2CreateTexture,
        .on_destroy_texture = &WebGL2DestroyTexture,
        .on_upload_pixels = &WebGL2UploadPixels,
        .on_upload_pixel_region = &WebGL2UploadPixelRegion,
        .on_begin_pass = &WebGL2BeginPass,
        .on_set_viewport = &WebGL2SetViewport,
        .on_set_scissor = &WebGL2SetScissor,
        .on_bind_pipeline = &WebGL2BindPipeline,
        .on_bind_vertex_buffer = &WebGL2BindVertexBuffer,
        .on_bind_index_buffer = &WebGL2BindIndexBuffer,
        .on_draw = &WebGL2Draw,
        .on_draw_indexed = &WebGL2DrawIndexed,
        .on_submit = &WebGL2Submit,
    };
    return kHooks;
}

} // namespace rhi::internal
