// The GL 3.3 core entry points Cenda's render passes use, resolved at run time through the
// host's proc-address function (cx_gl_load). Cenda links no GL library and includes no GL
// header: the types, enums and signatures below are the few it needs, as the GL 3.3 core
// specification defines them.
#pragma once

#include <cstddef>

#if defined(_WIN32) && !defined(_WIN64)
#define CENDA_GLAPI __stdcall
#else
#define CENDA_GLAPI
#endif

namespace cenda::gl {

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLint = int;
using GLuint = unsigned int;
using GLsizei = int;
using GLfloat = float;
using GLchar = char;
using GLsizeiptr = std::ptrdiff_t;
using GLuint64 = unsigned long long;
using GLsync = struct mason_gl_sync*;

inline constexpr GLenum FALSE_ = 0;
inline constexpr GLenum TRUE_ = 1;
inline constexpr GLenum NONE = 0;
inline constexpr GLenum NO_ERROR_ = 0;
inline constexpr GLenum TRIANGLES = 0x0004;
inline constexpr GLenum TRIANGLE_STRIP = 0x0005;
inline constexpr GLenum DEPTH_BUFFER_BIT = 0x00000100;
inline constexpr GLenum COLOR_BUFFER_BIT = 0x00004000;
inline constexpr GLenum LEQUAL = 0x0203;
inline constexpr GLenum DEPTH_WRITEMASK = 0x0B72;
inline constexpr GLenum DEPTH_FUNC = 0x0B74;
inline constexpr GLenum COLOR_WRITEMASK = 0x0C23;
inline constexpr GLenum UNSIGNED_INT = 0x1405;
inline constexpr GLenum DEPTH = 0x1801;
inline constexpr GLenum STENCIL = 0x1802;
inline constexpr GLenum DEPTH_COMPONENT = 0x1902;
inline constexpr GLenum NEAREST = 0x2600;
inline constexpr GLenum POLYGON_OFFSET_UNITS = 0x2A00;
inline constexpr GLenum POLYGON_OFFSET_FACTOR = 0x8038;
inline constexpr GLenum POLYGON_OFFSET_FILL = 0x8037;
inline constexpr GLenum POLYGON_OFFSET_LINE = 0x2A02;
inline constexpr GLenum BLEND_DST_RGB = 0x80C8;
inline constexpr GLenum BLEND_SRC_RGB = 0x80C9;
inline constexpr GLenum BLEND_DST_ALPHA = 0x80CA;
inline constexpr GLenum BLEND_SRC_ALPHA = 0x80CB;
inline constexpr GLenum DEPTH_COMPONENT24 = 0x81A6;
inline constexpr GLenum FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE = 0x8CD0;
inline constexpr GLenum FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE = 0x8216;
inline constexpr GLenum FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE = 0x8217;
inline constexpr GLenum DEPTH_STENCIL_ATTACHMENT = 0x821A;
inline constexpr GLenum DEPTH_STENCIL = 0x84F9;
inline constexpr GLenum UNSIGNED_INT_24_8 = 0x84FA;
inline constexpr GLenum RGBA16F = 0x881A;
inline constexpr GLenum DEPTH24_STENCIL8 = 0x88F0;
inline constexpr GLenum DEPTH_ATTACHMENT = 0x8D00;
inline constexpr GLenum STENCIL_ATTACHMENT = 0x8D20;
inline constexpr GLenum CULL_FACE = 0x0B44;
inline constexpr GLenum SCISSOR_TEST = 0x0C11;
inline constexpr GLenum DEPTH_TEST = 0x0B71;
inline constexpr GLenum DEPTH_CLAMP = 0x864F;
inline constexpr GLenum BLEND = 0x0BE2;
inline constexpr GLenum VIEWPORT = 0x0BA2;
inline constexpr GLenum TEXTURE_2D = 0x0DE1;
inline constexpr GLenum FLOAT = 0x1406;
inline constexpr GLenum RGBA = 0x1908;
inline constexpr GLenum LINEAR = 0x2601;
inline constexpr GLenum TEXTURE_MAG_FILTER = 0x2800;
inline constexpr GLenum TEXTURE_MIN_FILTER = 0x2801;
inline constexpr GLenum TEXTURE_WRAP_S = 0x2802;
inline constexpr GLenum TEXTURE_WRAP_T = 0x2803;
inline constexpr GLenum TEXTURE_BINDING_2D = 0x8069;
inline constexpr GLenum CLAMP_TO_EDGE = 0x812F;
inline constexpr GLenum TEXTURE0 = 0x84C0;
inline constexpr GLenum ACTIVE_TEXTURE = 0x84E0;
inline constexpr GLenum VERTEX_ARRAY_BINDING = 0x85B5;
inline constexpr GLenum RGBA32F = 0x8814;
inline constexpr GLenum ARRAY_BUFFER = 0x8892;
inline constexpr GLenum ARRAY_BUFFER_BINDING = 0x8894;
inline constexpr GLenum STATIC_DRAW = 0x88E4;
inline constexpr GLenum FRAGMENT_SHADER = 0x8B30;
inline constexpr GLenum VERTEX_SHADER = 0x8B31;
inline constexpr GLenum COMPILE_STATUS = 0x8B81;
inline constexpr GLenum LINK_STATUS = 0x8B82;
inline constexpr GLenum INFO_LOG_LENGTH = 0x8B84;
inline constexpr GLenum VALIDATE_STATUS = 0x8B83;
inline constexpr GLenum GEOMETRY_SHADER = 0x8DD9;
inline constexpr GLenum CURRENT_PROGRAM = 0x8B8D;
inline constexpr GLenum DRAW_FRAMEBUFFER_BINDING = 0x8CA6;
inline constexpr GLenum READ_FRAMEBUFFER = 0x8CA8;
inline constexpr GLenum DRAW_FRAMEBUFFER = 0x8CA9;
inline constexpr GLenum READ_FRAMEBUFFER_BINDING = 0x8CAA;
inline constexpr GLenum FRAMEBUFFER_COMPLETE = 0x8CD5;
inline constexpr GLenum COLOR_ATTACHMENT0 = 0x8CE0;
inline constexpr GLenum FRAMEBUFFER = 0x8D40;
inline constexpr GLenum ONE = 1;
inline constexpr GLenum SRC_ALPHA = 0x0302;
inline constexpr GLenum ONE_MINUS_SRC_ALPHA = 0x0303;
inline constexpr GLenum RED = 0x1903;
inline constexpr GLenum REPEAT = 0x2901;
inline constexpr GLenum TEXTURE_BINDING_3D = 0x806A;
inline constexpr GLenum TEXTURE_3D = 0x806F;
inline constexpr GLenum TEXTURE_WRAP_R = 0x8072;
inline constexpr GLenum RG = 0x8227;
inline constexpr GLenum R8 = 0x8229;
inline constexpr GLenum RG8 = 0x822B;
inline constexpr GLenum R32F = 0x822E;
inline constexpr GLenum RG16F = 0x822F;
inline constexpr GLenum SAMPLER_BINDING = 0x8919;
inline constexpr GLenum QUERY_RESULT = 0x8866;
inline constexpr GLenum QUERY_RESULT_AVAILABLE = 0x8867;
inline constexpr GLenum TIMESTAMP = 0x8E28;
inline constexpr GLenum COLOR_ATTACHMENT1 = 0x8CE1;
inline constexpr GLenum DYNAMIC_DRAW = 0x88E8;
inline constexpr GLenum UNIFORM_BUFFER = 0x8A11;
inline constexpr GLenum UNIFORM_BUFFER_BINDING = 0x8A28;
inline constexpr GLenum UNSIGNED_BYTE = 0x1401;
inline constexpr GLenum COLOR = 0x1800;
inline constexpr GLenum RGBA8 = 0x8058;
inline constexpr GLenum R11F_G11F_B10F = 0x8C3A;
inline constexpr GLenum FUNC_ADD = 0x8006;
inline constexpr GLenum FUNC_REVERSE_SUBTRACT = 0x800B;
inline constexpr GLenum BLEND_EQUATION_RGB = 0x8009;
inline constexpr GLenum BLEND_EQUATION_ALPHA = 0x883D;
inline constexpr GLenum DRAW_BUFFER0 = 0x8825;
inline constexpr GLenum DRAW_BUFFER1 = 0x8826;
inline constexpr GLenum UNPACK_ALIGNMENT = 0x0CF5;
inline constexpr GLuint INVALID_INDEX = 0xFFFFFFFFu;
// Mason lights (mlt_*): depth texture arrays for point shadows, the indirect atlas.
inline constexpr GLenum TEXTURE_2D_ARRAY = 0x8C1A;
inline constexpr GLenum TEXTURE_BINDING_2D_ARRAY = 0x8C1D;
inline constexpr GLenum CLAMP_TO_BORDER = 0x812D;
inline constexpr GLenum TEXTURE_BORDER_COLOR = 0x1004;
inline constexpr GLenum TEXTURE_COMPARE_MODE = 0x884C;
inline constexpr GLenum TEXTURE_COMPARE_FUNC = 0x884D;
inline constexpr GLenum COMPARE_REF_TO_TEXTURE = 0x884E;
inline constexpr GLenum LESS = 0x0201;
inline constexpr GLenum R16F = 0x822D;
inline constexpr GLenum FRAMEBUFFER_BINDING = 0x8CA6;
inline constexpr GLenum READ_BUFFER = 0x0C02;
inline constexpr GLenum DRAW_BUFFER = 0x0C01;
// Mason terrain (mtr_*): buffer textures, packed vertex attributes, upload rings, sparse arenas.
inline constexpr GLenum COPY_READ_BUFFER = 0x8F36;
inline constexpr GLenum COPY_WRITE_BUFFER = 0x8F37;
inline constexpr GLenum TEXTURE_BUFFER = 0x8C2A;
inline constexpr GLenum TEXTURE_BINDING_BUFFER = 0x8C2C;
inline constexpr GLenum MAX_TEXTURE_BUFFER_SIZE = 0x8C2B;
inline constexpr GLenum RGBA32UI = 0x8D70;
inline constexpr GLenum R32I = 0x8235;
// Mason model drawing (mmd_*): integer buffer textures, wireframes, thumbnail targets.
inline constexpr GLenum RG32UI = 0x823C;
inline constexpr GLenum RG16UI = 0x823A;
inline constexpr GLenum LINE = 0x1B01;
inline constexpr GLenum FRONT_AND_BACK = 0x0408;
inline constexpr GLenum POLYGON_MODE = 0x0B40;
inline constexpr GLenum FILL = 0x1B02;
inline constexpr GLenum LINE_WIDTH = 0x0B21;
inline constexpr GLenum CONTEXT_FLAGS = 0x821E;
inline constexpr GLenum SCISSOR_BOX = 0x0C10;
inline constexpr GLenum COLOR_CLEAR_VALUE = 0x0C22;
inline constexpr GLenum RENDERBUFFER = 0x8D41;
inline constexpr GLenum RENDERBUFFER_BINDING = 0x8CA7;
inline constexpr GLenum PIXEL_UNPACK_BUFFER = 0x88EC;
inline constexpr GLenum PIXEL_UNPACK_BUFFER_BINDING = 0x88EF;
inline constexpr GLbitfield MAP_INVALIDATE_RANGE_BIT = 0x0004;
inline constexpr GLbitfield MAP_UNSYNCHRONIZED_BIT = 0x0020;
inline constexpr GLenum BYTE = 0x1400;
inline constexpr GLenum SHORT = 0x1402;
inline constexpr GLenum UNSIGNED_SHORT = 0x1403;
inline constexpr GLenum HALF_FLOAT = 0x140B;
inline constexpr GLenum ELEMENT_ARRAY_BUFFER = 0x8893;
inline constexpr GLenum STREAM_DRAW = 0x88E0;
inline constexpr GLenum SAMPLE_BUFFERS = 0x80A8;
inline constexpr GLbitfield MAP_WRITE_BIT = 0x0002;
inline constexpr GLenum WAIT_FAILED = 0x911D;
inline constexpr GLbitfield DYNAMIC_STORAGE_BIT = 0x0100;
inline constexpr GLbitfield SPARSE_STORAGE_BIT_ARB = 0x0400;
inline constexpr GLenum SPARSE_BUFFER_PAGE_SIZE_ARB = 0x82F8;
// Mason volume inputs (mvi_*): noise volumes, streamed maps, mipmapped column caches.
inline constexpr GLenum RGB = 0x1907;
inline constexpr GLenum RGB16F = 0x881B;
inline constexpr GLenum LINEAR_MIPMAP_NEAREST = 0x2701;
inline constexpr GLenum LINEAR_MIPMAP_LINEAR = 0x2703;
inline constexpr GLenum TEXTURE_MAX_LEVEL = 0x813D;
inline constexpr GLenum UNPACK_ROW_LENGTH = 0x0CF2;
inline constexpr GLenum UNPACK_SKIP_ROWS = 0x0CF3;
inline constexpr GLenum UNPACK_SKIP_PIXELS = 0x0CF4;
inline constexpr GLenum UNPACK_SKIP_IMAGES = 0x806D;
inline constexpr GLenum UNPACK_IMAGE_HEIGHT = 0x806E;
// Mason particles (mfx_*).
inline constexpr GLbitfield VERTEX_ATTRIB_ARRAY_BARRIER_BIT = 0x0001;
inline constexpr GLenum MAX_TEXTURE_SIZE = 0x0D33;
inline constexpr GLenum DRAW_INDIRECT_BUFFER_BINDING = 0x8F43;
// Mason tile array (mta_*).
inline constexpr GLenum NEAREST_MIPMAP_LINEAR = 0x2702;
inline constexpr GLenum MAX_ARRAY_TEXTURE_LAYERS = 0x88FF;
inline constexpr GLenum TEXTURE_MAX_ANISOTROPY = 0x84FE;
inline constexpr GLenum MAX_TEXTURE_MAX_ANISOTROPY = 0x84FF;

// name, return type, parameter list
#define CENDA_GL_FUNCTIONS(X)                                                                        \
    X(glGetIntegerv, void, (GLenum pname, GLint* data))                                              \
    X(glIsEnabled, GLboolean, (GLenum cap))                                                          \
    X(glEnable, void, (GLenum cap))                                                                  \
    X(glDisable, void, (GLenum cap))                                                                 \
    X(glDepthMask, void, (GLboolean flag))                                                           \
    X(glViewport, void, (GLint x, GLint y, GLsizei width, GLsizei height))                           \
    X(glGetError, GLenum, (void))                                                                    \
    X(glGenFramebuffers, void, (GLsizei n, GLuint* framebuffers))                                    \
    X(glDeleteFramebuffers, void, (GLsizei n, const GLuint* framebuffers))                           \
    X(glBindFramebuffer, void, (GLenum target, GLuint framebuffer))                                  \
    X(glFramebufferTexture2D, void, (GLenum target, GLenum attachment, GLenum textarget,             \
                                     GLuint texture, GLint level))                                   \
    X(glCheckFramebufferStatus, GLenum, (GLenum target))                                             \
    X(glGenTextures, void, (GLsizei n, GLuint* textures))                                            \
    X(glDeleteTextures, void, (GLsizei n, const GLuint* textures))                                   \
    X(glBindTexture, void, (GLenum target, GLuint texture))                                          \
    X(glActiveTexture, void, (GLenum texture))                                                       \
    X(glTexImage2D, void, (GLenum target, GLint level, GLint internalformat, GLsizei width,          \
                           GLsizei height, GLint border, GLenum format, GLenum type,                 \
                           const void* pixels))                                                      \
    X(glTexParameteri, void, (GLenum target, GLenum pname, GLint param))                             \
    X(glCreateShader, GLuint, (GLenum type))                                                         \
    X(glShaderSource, void, (GLuint shader, GLsizei count, const GLchar* const* string,              \
                             const GLint* length))                                                   \
    X(glCompileShader, void, (GLuint shader))                                                        \
    X(glGetShaderiv, void, (GLuint shader, GLenum pname, GLint* params))                             \
    X(glGetShaderInfoLog, void, (GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog))  \
    X(glDeleteShader, void, (GLuint shader))                                                         \
    X(glCreateProgram, GLuint, (void))                                                               \
    X(glAttachShader, void, (GLuint program, GLuint shader))                                         \
    X(glDetachShader, void, (GLuint program, GLuint shader))                                         \
    X(glLinkProgram, void, (GLuint program))                                                         \
    X(glGetProgramiv, void, (GLuint program, GLenum pname, GLint* params))                           \
    X(glGetProgramInfoLog, void, (GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog))\
    X(glDeleteProgram, void, (GLuint program))                                                       \
    X(glUseProgram, void, (GLuint program))                                                          \
    X(glGetUniformLocation, GLint, (GLuint program, const GLchar* name))                             \
    X(glUniform1f, void, (GLint location, GLfloat v0))                                               \
    X(glUniform1i, void, (GLint location, GLint v0))                                                 \
    X(glUniform3f, void, (GLint location, GLfloat v0, GLfloat v1, GLfloat v2))                       \
    X(glGenVertexArrays, void, (GLsizei n, GLuint* arrays))                                          \
    X(glDeleteVertexArrays, void, (GLsizei n, const GLuint* arrays))                                 \
    X(glBindVertexArray, void, (GLuint array))                                                       \
    X(glGenBuffers, void, (GLsizei n, GLuint* buffers))                                              \
    X(glDeleteBuffers, void, (GLsizei n, const GLuint* buffers))                                     \
    X(glBindBuffer, void, (GLenum target, GLuint buffer))                                            \
    X(glBufferData, void, (GLenum target, GLsizeiptr size, const void* data, GLenum usage))          \
    X(glVertexAttribPointer, void, (GLuint index, GLint size, GLenum type, GLboolean normalized,      \
                                    GLsizei stride, const void* pointer))                            \
    X(glEnableVertexAttribArray, void, (GLuint index))                                               \
    X(glDrawArrays, void, (GLenum mode, GLint first, GLsizei count))                                 \
    X(glGetBooleanv, void, (GLenum pname, GLboolean* data))                                          \
    X(glGetFloatv, void, (GLenum pname, GLfloat* data))                                              \
    X(glDepthFunc, void, (GLenum func))                                                              \
    X(glColorMask, void, (GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha))          \
    X(glPolygonOffset, void, (GLfloat factor, GLfloat units))                                        \
    X(glDrawBuffer, void, (GLenum buf))                                                              \
    X(glBlitFramebuffer, void, (GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0,     \
                                GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask,              \
                                GLenum filter))                                                      \
    X(glCopyTexSubImage2D, void, (GLenum target, GLint level, GLint xoffset, GLint yoffset, GLint x, \
                                  GLint y, GLsizei width, GLsizei height))                           \
    X(glGetFramebufferAttachmentParameteriv, void, (GLenum target, GLenum attachment, GLenum pname,  \
                                                    GLint* params))                                  \
    X(glUniform2f, void, (GLint location, GLfloat v0, GLfloat v1))                                   \
    X(glUniform4f, void, (GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3))           \
    X(glUniform1fv, void, (GLint location, GLsizei count, const GLfloat* value))                     \
    X(glUniform4fv, void, (GLint location, GLsizei count, const GLfloat* value))                     \
    X(glUniformMatrix4fv, void, (GLint location, GLsizei count, GLboolean transpose,                 \
                                 const GLfloat* value))                                              \
    X(glTexImage3D, void, (GLenum target, GLint level, GLint internalformat, GLsizei width,          \
                           GLsizei height, GLsizei depth, GLint border, GLenum format, GLenum type,  \
                           const void* pixels))                                                      \
    X(glCopyTexSubImage3D, void, (GLenum target, GLint level, GLint xoffset, GLint yoffset,          \
                                  GLint zoffset, GLint x, GLint y, GLsizei width, GLsizei height))   \
    X(glDrawBuffers, void, (GLsizei n, const GLenum* bufs))                                          \
    X(glBlendFuncSeparate, void, (GLenum srcRGB, GLenum dstRGB, GLenum srcAlpha, GLenum dstAlpha))   \
    X(glBlendEquationSeparate, void, (GLenum modeRGB, GLenum modeAlpha))                             \
    X(glClearBufferfv, void, (GLenum buffer, GLint drawbuffer, const GLfloat* value))                \
    X(glPixelStorei, void, (GLenum pname, GLint param))                                              \
    X(glTexSubImage3D, void, (GLenum target, GLint level, GLint xoffset, GLint yoffset,              \
                              GLint zoffset, GLsizei width, GLsizei height, GLsizei depth,           \
                              GLenum format, GLenum type, const void* pixels))                       \
    X(glBindSampler, void, (GLuint unit, GLuint sampler))                                            \
    X(glClearColor, void, (GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha))                 \
    X(glClear, void, (GLbitfield mask))                                                              \
    X(glUniform3fv, void, (GLint location, GLsizei count, const GLfloat* value))                     \
    X(glUniform2i, void, (GLint location, GLint v0, GLint v1))                                       \
    X(glUniform3i, void, (GLint location, GLint v0, GLint v1, GLint v2))                             \
    X(glGenQueries, void, (GLsizei n, GLuint* ids))                                                  \
    X(glDeleteQueries, void, (GLsizei n, const GLuint* ids))                                         \
    X(glQueryCounter, void, (GLuint id, GLenum target))                                              \
    X(glBeginQuery, void, (GLenum target, GLuint id))                                                \
    X(glEndQuery, void, (GLenum target))                                                             \
    X(glGetQueryObjectiv, void, (GLuint id, GLenum pname, GLint* params))                            \
    X(glGetQueryObjectui64v, void, (GLuint id, GLenum pname, GLuint64* params))                      \
    X(glBufferSubData, void, (GLenum target, GLsizeiptr offset, GLsizeiptr size, const void* data))  \
    X(glBindBufferBase, void, (GLenum target, GLuint index, GLuint buffer))                          \
    X(glGetUniformBlockIndex, GLuint, (GLuint program, const GLchar* uniformBlockName))              \
    X(glUniformBlockBinding, void, (GLuint program, GLuint uniformBlockIndex,                        \
                                    GLuint uniformBlockBinding))                                     \
    X(glFramebufferTextureLayer, void, (GLenum target, GLenum attachment, GLuint texture,            \
                                        GLint level, GLint layer))                                   \
    X(glTexParameterfv, void, (GLenum target, GLenum pname, const GLfloat* params))                  \
    X(glReadBuffer, void, (GLenum src))                                                              \
    X(glDrawElements, void, (GLenum mode, GLsizei count, GLenum type, const void* indices))          \
    X(glDrawElementsBaseVertex, void, (GLenum mode, GLsizei count, GLenum type, const void* indices, \
                                       GLint basevertex))                                            \
    X(glMultiDrawElementsBaseVertex, void, (GLenum mode, const GLsizei* count, GLenum type,          \
                                            const void* const* indices, GLsizei drawcount,           \
                                            const GLint* basevertex))                                \
    X(glDrawArraysInstanced, void, (GLenum mode, GLint first, GLsizei count, GLsizei instancecount)) \
    X(glDrawElementsInstanced, void, (GLenum mode, GLsizei count, GLenum type, const void* indices,  \
                                      GLsizei instancecount))                                        \
    X(glTexBuffer, void, (GLenum target, GLenum internalformat, GLuint buffer))                      \
    X(glVertexAttribIPointer, void, (GLuint index, GLint size, GLenum type, GLsizei stride,          \
                                     const void* pointer))                                           \
    X(glUnmapBuffer, GLboolean, (GLenum target))                                                     \
    X(glPolygonMode, void, (GLenum face, GLenum mode))                                               \
    X(glLineWidth, void, (GLfloat width))                                                            \
    X(glScissor, void, (GLint x, GLint y, GLsizei width, GLsizei height))                            \
    X(glGenRenderbuffers, void, (GLsizei n, GLuint* renderbuffers))                                  \
    X(glDeleteRenderbuffers, void, (GLsizei n, const GLuint* renderbuffers))                         \
    X(glBindRenderbuffer, void, (GLenum target, GLuint renderbuffer))                                \
    X(glRenderbufferStorage, void, (GLenum target, GLenum format, GLsizei width, GLsizei height))    \
    X(glFramebufferRenderbuffer, void, (GLenum target, GLenum attachment, GLenum renderbuffertarget, \
                                        GLuint renderbuffer))                                        \
    X(glVertexAttribDivisor, void, (GLuint index, GLuint divisor))                                   \
    X(glVertexAttrib4f, void, (GLuint index, GLfloat x, GLfloat y, GLfloat z, GLfloat w))            \
    X(glDisableVertexAttribArray, void, (GLuint index))                                              \
    X(glCopyBufferSubData, void, (GLenum read, GLenum write, GLsizeiptr read_offset,                 \
                                  GLsizeiptr write_offset, GLsizeiptr size))                         \
    X(glMapBufferRange, void*, (GLenum target, GLsizeiptr offset, GLsizeiptr length,                 \
                                GLbitfield access))                                                  \
    X(glFenceSync, GLsync, (GLenum condition, GLbitfield flags))                                     \
    X(glClientWaitSync, GLenum, (GLsync sync, GLbitfield flags, GLuint64 timeout))                   \
    X(glDeleteSync, void, (GLsync sync))                                                             \
    X(glGetIntegeri_v, void, (GLenum target, GLuint index, GLint* data))                             \
    X(glTexSubImage2D, void, (GLenum target, GLint level, GLint xoffset, GLint yoffset,              \
                              GLsizei width, GLsizei height, GLenum format, GLenum type,             \
                              const void* pixels))                                                   \
    X(glGenerateMipmap, void, (GLenum target))                                                       \
    X(glValidateProgram, void, (GLuint program))

struct Api {
#define CENDA_GL_MEMBER(name, ret, params) ret(CENDA_GLAPI* name) params = nullptr;
    CENDA_GL_FUNCTIONS(CENDA_GL_MEMBER)
#undef CENDA_GL_MEMBER
    // Null without GL 4.4 / ARB_buffer_storage.
    void(CENDA_GLAPI* glBufferStorage)(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags) = nullptr;
    // Null without ARB_sparse_buffer.
    void(CENDA_GLAPI* glBufferPageCommitmentARB)(GLenum target, GLsizeiptr offset, GLsizeiptr size,
                                                 GLboolean commit) = nullptr;
};

// The process-wide table; valid once loaded() is true.
const Api& api();
bool loaded();

// ---- GL 4.3 (compute, indirect draws): optional --------------------------------------------------

inline constexpr GLenum COMPUTE_SHADER = 0x91B9;
inline constexpr GLenum SHADER_STORAGE_BUFFER = 0x90D2;
inline constexpr GLenum SHADER_STORAGE_BUFFER_BINDING = 0x90D3;
inline constexpr GLenum SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT = 0x90DF;
inline constexpr GLenum DRAW_INDIRECT_BUFFER = 0x8F3F;
inline constexpr GLenum DISPATCH_INDIRECT_BUFFER = 0x90EE;
inline constexpr GLenum DISPATCH_INDIRECT_BUFFER_BINDING = 0x90EF;
inline constexpr GLenum DYNAMIC_COPY = 0x88EA;
inline constexpr GLbitfield COMMAND_BARRIER_BIT = 0x0040;
inline constexpr GLbitfield BUFFER_UPDATE_BARRIER_BIT = 0x0200;
inline constexpr GLbitfield SHADER_STORAGE_BARRIER_BIT = 0x2000;
inline constexpr GLenum R32UI = 0x8236;
inline constexpr GLenum RED_INTEGER = 0x8D94;
inline constexpr GLenum SYNC_GPU_COMMANDS_COMPLETE = 0x9117;
inline constexpr GLbitfield SYNC_FLUSH_COMMANDS_BIT = 0x0001;
inline constexpr GLenum ALREADY_SIGNALED = 0x911A;
inline constexpr GLenum TIMEOUT_EXPIRED = 0x911B;
inline constexpr GLenum CONDITION_SATISFIED = 0x911C;
inline constexpr GLenum DEPTH_STENCIL_TEXTURE_MODE = 0x90EA;
inline constexpr GLbitfield MAP_READ_BIT = 0x0001;
inline constexpr GLbitfield MAP_PERSISTENT_BIT = 0x0040;
inline constexpr GLbitfield MAP_COHERENT_BIT = 0x0080;
inline constexpr GLbitfield CLIENT_STORAGE_BIT = 0x0200;

#define CENDA_GL43_FUNCTIONS(X)                                                                      \
    X(glUniform1ui, void, (GLint location, GLuint v0))                                               \
    X(glDispatchCompute, void, (GLuint x, GLuint y, GLuint z))                                       \
    X(glDispatchComputeIndirect, void, (GLsizeiptr indirect))                                        \
    X(glMemoryBarrier, void, (GLbitfield barriers))                                                  \
    X(glBindBufferRange, void, (GLenum target, GLuint index, GLuint buffer, GLsizeiptr offset,       \
                                GLsizeiptr size))                                                    \
    X(glClearBufferSubData, void, (GLenum target, GLenum internalformat, GLsizeiptr offset,          \
                                   GLsizeiptr size, GLenum format, GLenum type, const void* data))   \
    X(glMultiDrawElementsIndirect, void, (GLenum mode, GLenum type, const void* indirect,            \
                                          GLsizei drawcount, GLsizei stride))                        \
    X(glTexStorage2D, void, (GLenum target, GLsizei levels, GLenum internalformat, GLsizei width,    \
                             GLsizei height))                                                        \
    X(glGetTexParameteriv, void, (GLenum target, GLenum pname, GLint* params))                       \
    X(glDrawArraysIndirect, void, (GLenum mode, const void* indirect))                               \
    X(glGenSamplers, void, (GLsizei count, GLuint* samplers))                                        \
    X(glDeleteSamplers, void, (GLsizei count, const GLuint* samplers))                               \
    X(glSamplerParameteri, void, (GLuint sampler, GLenum pname, GLint param))

struct Api43 {
#define CENDA_GL_MEMBER(name, ret, params) ret(CENDA_GLAPI* name) params = nullptr;
    CENDA_GL43_FUNCTIONS(CENDA_GL_MEMBER)
#undef CENDA_GL_MEMBER
};

// The GL 4.3 table, or null when the context load() ran on is older.
const Api43* api43();

// Resolves every entry point; on a missing one returns false and names it in `missing`,
// keeping the previous table.
using GetProc = void (*(*)(const char*))(void);
bool load(GetProc get_proc, const char** missing);

}  // namespace cenda::gl
