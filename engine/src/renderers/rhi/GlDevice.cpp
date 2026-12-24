#ifndef GLEW_STATIC
#define GLEW_STATIC
#endif
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include "engine/renderers/rhi/Device.hpp"
#include "engine/renderers/gl/GlShader.hpp"
#include "engine/platform/Window.hpp"
#include "engine/core/Log.hpp"
#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace engine::rhi
{
    namespace
    {
        struct GlBuffer final : Buffer
        {
            GLuint m_name = 0;
            GLenum m_target = GL_UNIFORM_BUFFER;
            ~GlBuffer() override
            {
                if (m_name)
                {
                    glDeleteBuffers(1, &m_name);
                }
            }
        };
        struct GlTexture final : Texture
        {
            GLuint m_name = 0;
            ~GlTexture() override
            {
                if (m_name)
                {
                    glDeleteTextures(1, &m_name);
                }
            }
        };
        struct GlSampler final : Sampler
        {
            GLuint m_name = 0;
            ~GlSampler() override
            {
                if (m_name)
                {
                    glDeleteSamplers(1, &m_name);
                }
            }
        };
        struct GlGeometry final : Geometry
        {
            GLuint m_vao = 0, m_vertices = 0, m_indices = 0;
            ~GlGeometry() override
            {
                if (m_vao)
                {
                    glDeleteVertexArrays(1, &m_vao);
                }
                if (m_vertices)
                {
                    glDeleteBuffers(1, &m_vertices);
                }
                if (m_indices)
                {
                    glDeleteBuffers(1, &m_indices);
                }
            }
        };
        struct GlPipeline final : Pipeline
        {
            GlProgram m_program;
            PipelineDesc m_desc;
        };
        struct GlTarget final : RenderTarget
        {
            GLuint m_name = 0;
            ~GlTarget() override
            {
                if (m_name)
                {
                    glDeleteFramebuffers(1, &m_name);
                }
            }
        };
        GLsizei checked(uint32_t count)
        {
            if (count > static_cast<uint32_t>(std::numeric_limits<GLsizei>::max()))
            {
                throw std::out_of_range("OpenGL count exceeds GLsizei");
            }
            return static_cast<GLsizei>(count);
        }
        GLenum internalFormat(Format format)
        {
            switch (format)
            {
            case Format::Rgba8:
            case Format::Bgra8:
                return GL_RGBA8;
            case Format::Rgba8Srgb:
                return GL_SRGB8_ALPHA8;
            case Format::Rgba32Float:
                return GL_RGBA32F;
            case Format::R32Uint:
                return GL_R32UI;
            case Format::Depth32:
                return GL_DEPTH_COMPONENT32F;
            }
            throw std::invalid_argument("Invalid texture format");
        }
        void toggle(GLenum capability, bool enabled)
        {
            if (enabled)
            {
                glEnable(capability);
            }
            else
            {
                glDisable(capability);
            }
        }
        void GLAPIENTRY debug(GLenum, GLenum, GLuint id, GLenum severity, GLsizei, const GLchar *message, const void *)
        {
            if (severity == GL_DEBUG_SEVERITY_HIGH)
            {
                Log::error("GL [{}] {}", id, message);
            }
            else if (severity == GL_DEBUG_SEVERITY_MEDIUM)
            {
                Log::warn("GL [{}] {}", id, message);
            }
        }

        class GlDevice final : public Device, public CommandList
        {
        public:
            ~GlDevice() override
            {
                if (m_constants)
                {
                    glDeleteBuffers(1, &m_constants);
                }
                if (m_emptyVao)
                {
                    glDeleteVertexArrays(1, &m_emptyVao);
                }
            }
            void initialize() override
            {
                glewExperimental = GL_TRUE;
                if (glewInit() != GLEW_OK)
                {
                    throw std::runtime_error("OpenGL GLEW initialization failed");
                }
                glGetError();
                glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
                glDebugMessageCallback(debug, nullptr);
                glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
                glCreateVertexArrays(1, &m_emptyVao);
                glCreateBuffers(1, &m_constants);
                glNamedBufferData(m_constants, 128, nullptr, GL_DYNAMIC_DRAW);
            }
            void waitIdle() override { glFinish(); }
            Frame beginFrame() override
            {
                int width = 0, height = 0;
                auto *window = glfwGetCurrentContext();
                glfwGetFramebufferSize(window, &width, &height);
                if (width <= 0 || height <= 0 || glfwGetWindowAttrib(window, GLFW_ICONIFIED))
                {
                    return {};
                }
                m_color.m_width = m_depth.m_width = m_target.m_width = static_cast<uint32_t>(width);
                m_color.m_height = m_depth.m_height = m_target.m_height = static_cast<uint32_t>(height);
                m_depth.m_format = Format::Depth32;
                m_target.m_colors = {&m_color};
                m_target.m_depth = &m_depth;
                return {this, &m_target, 0};
            }
            void endFrame() override { glFlush(); }
            void present(Window &window) override { window.swapBuffers(); }
            bool flippedViewport() const override { return true; }
            Api api() const override { return Api::OpenGL; }
            bool wireframeSupported() const override { return true; }
            Format surfaceFormat() const override { return Format::Rgba8; }
            std::unique_ptr<Buffer> createBuffer(size_t size, BufferUsage usage) override
            {
                if (!size)
                {
                    throw std::invalid_argument("Empty GPU buffer");
                }
                auto out = std::make_unique<GlBuffer>();
                out->m_size = size;
                out->m_target = usage == BufferUsage::Storage ? GL_SHADER_STORAGE_BUFFER : GL_UNIFORM_BUFFER;
                glCreateBuffers(1, &out->m_name);
                glNamedBufferData(out->m_name, static_cast<GLsizeiptr>(size), nullptr, GL_DYNAMIC_DRAW);
                return out;
            }
            void write(Buffer &buffer, std::span<const std::byte> data) override
            {
                if (data.size() > buffer.m_size)
                {
                    throw std::out_of_range("GPU buffer write overflow");
                }
                glNamedBufferSubData(dynamic_cast<GlBuffer &>(buffer).m_name, 0, static_cast<GLsizeiptr>(data.size()),
                                     data.data());
            }
            std::unique_ptr<Texture> createTexture(uint32_t width, uint32_t height, Format format,
                                                   std::span<const uint8_t> rgba) override
            {
                if (!width || !height ||
                    (!rgba.empty() && (uint64_t(width) * height * 4 != rgba.size() ||
                                       (format != Format::Rgba8 && format != Format::Rgba8Srgb))))
                {
                    throw std::invalid_argument("Invalid GPU texture");
                }
                auto out = std::make_unique<GlTexture>();
                out->m_width = width;
                out->m_height = height;
                out->m_format = format;
                const GLsizei levels = rgba.empty() ? 1 : std::bit_width(std::max(width, height));
                glCreateTextures(GL_TEXTURE_2D, 1, &out->m_name);
                glTextureStorage2D(out->m_name, levels, internalFormat(format), checked(width), checked(height));
                if (!rgba.empty())
                {
                    glTextureSubImage2D(out->m_name, 0, 0, 0, checked(width), checked(height), GL_RGBA, GL_UNSIGNED_BYTE,
                                        rgba.data());
                    glGenerateTextureMipmap(out->m_name);
                }
                return out;
            }
            std::unique_ptr<Sampler> createSampler(bool comparison) override
            {
                auto out = std::make_unique<GlSampler>();
                glCreateSamplers(1, &out->m_name);
                glSamplerParameteri(out->m_name, GL_TEXTURE_MIN_FILTER, comparison ? GL_LINEAR : GL_LINEAR_MIPMAP_LINEAR);
                glSamplerParameteri(out->m_name, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glSamplerParameteri(out->m_name, GL_TEXTURE_WRAP_S, comparison ? GL_CLAMP_TO_BORDER : GL_REPEAT);
                glSamplerParameteri(out->m_name, GL_TEXTURE_WRAP_T, comparison ? GL_CLAMP_TO_BORDER : GL_REPEAT);
                if (comparison)
                {
                    glSamplerParameteri(out->m_name, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
                    glSamplerParameteri(out->m_name, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
                    const std::array<float, 4> border{1, 1, 1, 1};
                    glSamplerParameterfv(out->m_name, GL_TEXTURE_BORDER_COLOR, border.data());
                }
                return out;
            }
            std::unique_ptr<Geometry> createGeometry(std::span<const std::byte> vertices, uint32_t stride,
                                                     std::span<const VertexAttribute> attributes,
                                                     std::span<const uint32_t> indices) override
            {
                if (!stride || vertices.empty() || vertices.size() % stride || indices.empty())
                {
                    throw std::invalid_argument("Invalid GPU geometry");
                }
                auto out = std::make_unique<GlGeometry>();
                out->m_indexCount = static_cast<uint32_t>(indices.size());
                glCreateVertexArrays(1, &out->m_vao);
                glCreateBuffers(1, &out->m_vertices);
                glCreateBuffers(1, &out->m_indices);
                glNamedBufferData(out->m_vertices, static_cast<GLsizeiptr>(vertices.size()), vertices.data(), GL_STATIC_DRAW);
                glNamedBufferData(out->m_indices, static_cast<GLsizeiptr>(indices.size_bytes()), indices.data(),
                                  GL_STATIC_DRAW);
                glVertexArrayVertexBuffer(out->m_vao, 0, out->m_vertices, 0, checked(stride));
                glVertexArrayElementBuffer(out->m_vao, out->m_indices);
                for (const auto &attribute : attributes)
                {
                    const GLint count = attribute.m_type == AttributeType::Float2   ? 2
                                        : attribute.m_type == AttributeType::Float3 ? 3
                                                                                    : 4;
                    glEnableVertexArrayAttrib(out->m_vao, attribute.m_location);
                    if (attribute.m_type == AttributeType::Int4)
                    {
                        glVertexArrayAttribIFormat(out->m_vao, attribute.m_location, count, GL_INT, attribute.m_offset);
                    }
                    else
                    {
                        glVertexArrayAttribFormat(out->m_vao, attribute.m_location, count, GL_FLOAT, GL_FALSE,
                                                  attribute.m_offset);
                    }
                    glVertexArrayAttribBinding(out->m_vao, attribute.m_location, 0);
                }
                return out;
            }
            std::unique_ptr<Pipeline> createPipeline(const PipelineDesc &desc) override
            {
                if (!desc.m_computeShader.empty())
                {
                    throw std::invalid_argument("OpenGL RHI does not support compute pipelines");
                }
                const std::string root = CANDY_COMMON_SHADERS_DIR;
                auto program = GlProgram::createFromFile(
                    root + "/" + desc.m_vertexShader, desc.m_fragmentShader.empty() ? "" : root + "/" + desc.m_fragmentShader,
                    "#define CANDY_OPENGL 1\n");
                if (!program)
                {
                    throw std::runtime_error(program.error().message);
                }
                auto out = std::make_unique<GlPipeline>();
                out->m_program = std::move(*program);
                out->m_desc = desc;
                return out;
            }
            std::unique_ptr<RenderTarget> createTarget(std::span<const Texture *const> colors, const Texture *depth) override
            {
                if (colors.empty() && !depth)
                {
                    throw std::invalid_argument("Render target has no attachments");
                }
                auto out = std::make_unique<GlTarget>();
                out->m_colors.assign(colors.begin(), colors.end());
                out->m_depth = depth;
                const auto *size = depth ? depth : colors.front();
                out->m_width = size->m_width;
                out->m_height = size->m_height;
                glCreateFramebuffers(1, &out->m_name);
                std::vector<GLenum> attachments;
                for (uint32_t i = 0; i < colors.size(); ++i)
                {
                    glNamedFramebufferTexture(out->m_name, GL_COLOR_ATTACHMENT0 + i,
                                              dynamic_cast<const GlTexture &>(*colors[i]).m_name, 0);
                    attachments.push_back(GL_COLOR_ATTACHMENT0 + i);
                }
                if (depth)
                {
                    glNamedFramebufferTexture(out->m_name, GL_DEPTH_ATTACHMENT, dynamic_cast<const GlTexture &>(*depth).m_name,
                                              0);
                }
                if (attachments.empty())
                {
                    glNamedFramebufferDrawBuffer(out->m_name, GL_NONE);
                    glNamedFramebufferReadBuffer(out->m_name, GL_NONE);
                }
                else
                {
                    glNamedFramebufferDrawBuffers(out->m_name, static_cast<GLsizei>(attachments.size()), attachments.data());
                }
                if (glCheckNamedFramebufferStatus(out->m_name, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                {
                    throw std::runtime_error("Incomplete RHI framebuffer");
                }
                return out;
            }
            std::vector<std::byte> readTexture(const Texture &texture) override
            {
                waitIdle();
                const auto &native = dynamic_cast<const GlTexture &>(texture);
                GLint previous = 0;
                glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
                GLuint fbo = 0;
                if (native.m_name)
                {
                    glCreateFramebuffers(1, &fbo);
                    glNamedFramebufferTexture(fbo,
                                              texture.m_format == Format::Depth32 ? GL_DEPTH_ATTACHMENT : GL_COLOR_ATTACHMENT0,
                                              native.m_name, 0);
                }
                if (fbo && texture.m_format == Format::Depth32)
                {
                    glNamedFramebufferDrawBuffer(fbo, GL_NONE);
                }
                glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
                glReadBuffer(fbo ? (texture.m_format == Format::Depth32 ? GL_NONE : GL_COLOR_ATTACHMENT0) : GL_BACK);
                const size_t pixelBytes = texture.m_format == Format::Rgba32Float ? 16 : 4;
                const size_t stride = texture.m_width * pixelBytes;
                std::vector<std::byte> pixels(stride * texture.m_height), flipped(pixels.size());
                glReadPixels(0, 0, checked(texture.m_width), checked(texture.m_height),
                             texture.m_format == Format::Depth32   ? GL_DEPTH_COMPONENT
                             : texture.m_format == Format::R32Uint ? GL_RED_INTEGER
                                                                   : GL_RGBA,
                             texture.m_format == Format::R32Uint ? GL_UNSIGNED_INT
                             : texture.m_format == Format::Rgba32Float || texture.m_format == Format::Depth32
                                 ? GL_FLOAT
                                 : GL_UNSIGNED_BYTE,
                             pixels.data());
                glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previous));
                glDeleteFramebuffers(1, &fbo);
                for (uint32_t y = 0; y < texture.m_height; ++y)
                {
                    std::memcpy(flipped.data() + y * stride, pixels.data() + (texture.m_height - 1 - y) * stride, stride);
                }
                return flipped;
            }
            void transition(const Texture &, Access, Access) override {} // Raster dependencies are implicit in OpenGL.
            void beginRendering(const RenderTarget &target, const ClearValue &clear) override
            {
                glBindFramebuffer(GL_FRAMEBUFFER, dynamic_cast<const GlTarget &>(target).m_name);
                glViewport(0, 0, checked(target.m_width), checked(target.m_height));
                glDisable(GL_SCISSOR_TEST);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthMask(GL_TRUE);
                if (clear.m_clearColorEnabled)
                {
                    for (uint32_t i = 0; i < target.m_colors.size(); ++i)
                    {
                        if (target.m_colors[i]->m_format == Format::R32Uint)
                        {
                            glClearBufferuiv(GL_COLOR, static_cast<GLint>(i), clear.m_integerColor.data());
                        }
                        else
                        {
                            glClearBufferfv(GL_COLOR, static_cast<GLint>(i), clear.m_color.data());
                        }
                    }
                }
                if (clear.m_clearDepthEnabled && target.m_depth)
                {
                    glClearBufferfv(GL_DEPTH, 0, &clear.m_depth);
                }
            }
            void endRendering() override {}
            void bindPipeline(const Pipeline &pipeline) override
            {
                m_pipeline = &dynamic_cast<const GlPipeline &>(pipeline);
                const auto &state = m_pipeline->m_desc;
                m_pipeline->m_program.use();
                toggle(GL_DEPTH_TEST, state.m_depthTest);
                glDepthMask(state.m_depthWrite ? GL_TRUE : GL_FALSE);
                glDepthFunc(state.m_depthLessEqual ? GL_LEQUAL : GL_LESS);
                toggle(GL_CULL_FACE, state.m_cullBack);
                glCullFace(GL_BACK);
                toggle(GL_BLEND, state.m_blend);
                glBlendEquation(GL_FUNC_ADD);
                glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glPolygonMode(GL_FRONT_AND_BACK, state.m_wireframe ? GL_LINE : GL_FILL);
                toggle(GL_POLYGON_OFFSET_FILL, state.m_depthBias != 0 || state.m_slopeBias != 0);
                glPolygonOffset(state.m_slopeBias, state.m_depthBias);
            }
            void bindGeometry(const Geometry &geometry) override
            {
                glBindVertexArray(dynamic_cast<const GlGeometry &>(geometry).m_vao);
            }
            void bindResources(const Bindings &bindings) override
            {
                for (const auto &binding : bindings.m_buffers)
                {
                    const auto &buffer = dynamic_cast<const GlBuffer &>(*binding.m_buffer);
                    glBindBufferBase(buffer.m_target, binding.m_slot, buffer.m_name);
                }
                for (const auto &binding : bindings.m_textures)
                {
                    const auto found = std::find_if(
                        m_pipeline->m_desc.m_bindings.begin(), m_pipeline->m_desc.m_bindings.end(), [&](const auto &layout)
                        { return layout.m_slot == binding.m_slot && layout.m_type == BindingType::Texture; });
                    if (found == m_pipeline->m_desc.m_bindings.end() || found->m_count != binding.m_textures.size())
                    {
                        throw std::invalid_argument("Invalid RHI texture binding");
                    }
                    for (uint32_t i = 0; i < binding.m_textures.size(); ++i)
                    {
                        glBindTextureUnit(found->m_textureUnit + i,
                                          dynamic_cast<const GlTexture &>(*binding.m_textures[i]).m_name);
                        glBindSampler(found->m_textureUnit + i, dynamic_cast<const GlSampler &>(*binding.m_sampler).m_name);
                    }
                }
            }
            void setConstants(std::span<const std::byte> constants) override
            {
                if (constants.size() > m_pipeline->m_desc.m_constantBytes || constants.size() > 128)
                {
                    throw std::out_of_range("RHI constant overflow");
                }
                glNamedBufferSubData(m_constants, 0, static_cast<GLsizeiptr>(constants.size()), constants.data());
                glBindBufferBase(GL_UNIFORM_BUFFER, 4, m_constants);
            }
            void draw(const Draw &draw) override
            {
                glBindVertexArray(m_emptyVao);
                glDrawArraysInstancedBaseInstance(m_pipeline->m_desc.m_lines ? GL_LINES : GL_TRIANGLES, checked(draw.m_first),
                                                  checked(draw.m_count), checked(draw.m_instances), draw.m_firstInstance);
            }
            void drawIndexed(const Draw &draw) override
            {
                glDrawElementsInstancedBaseVertexBaseInstance(
                    m_pipeline->m_desc.m_lines ? GL_LINES : GL_TRIANGLES, checked(draw.m_count), GL_UNSIGNED_INT,
                    reinterpret_cast<const void *>(static_cast<uintptr_t>(draw.m_first) * 4), checked(draw.m_instances),
                    draw.m_vertexOffset, draw.m_firstInstance);
            }

        private:
            GLuint m_constants = 0, m_emptyVao = 0;
            GlTexture m_color, m_depth;
            GlTarget m_target;
            const GlPipeline *m_pipeline = nullptr;
        };
    } // namespace

    unsigned glTextureName(const Texture &texture) { return dynamic_cast<const GlTexture &>(texture).m_name; }
    std::unique_ptr<Device> createGlDevice() { return std::make_unique<GlDevice>(); }
} // namespace engine::rhi
