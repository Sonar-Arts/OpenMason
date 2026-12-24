/* Mason compute kernels (mcp_*): a GL 4.3 compute program that knows its own inputs. Consumed by the
 * engine's native passes and by Java via FFM (com.openmason.engine.rendering.compute.ComputeKernel).
 *
 * A kernel is plain GLSL. What it takes is read from its declarations, one per line, in this form:
 *     layout(local_size_x = 64) in;
 *     layout(std430, binding = 0) readonly buffer Meshes { MeshMeta meshes[]; };
 *     uniform vec4 planes[6];
 * so a caller binds buffers and sets uniforms by the name the shader uses, and a wrong name, type or
 * array length is an error with the kernel's name in it instead of a draw that silently does nothing.
 *
 * Contract notes:
 *  - One pass: mcp_begin (saves the bound program), any number of bind / set / dispatch, mcp_end
 *    (restores it, and leaves the binding points of the kernel's buffers and GL_SHADER_STORAGE_BUFFER
 *    itself at 0). Memory barriers are the caller's: only it knows who reads the results.
 *  - Lives in libcenda_kernels with its OWN handshake (mcp_abi_version). GL comes from cx_gl_load.
 *  - Threading: the GL thread. mcp_last_error is per thread.
 *  - Errors: int32_t functions return MCP_OK (or a documented non-negative value) or MCP_ERR_*.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCP_ABI_VERSION 1

enum {
    MCP_OK = 0,
    MCP_ERR_ARG = -1,   /* null pointer, no such buffer or uniform, wrong type */
    MCP_ERR_GL = -3,    /* GL not loaded, older than 4.3, or the driver refused the program */
    MCP_ERR_SOURCE = -5 /* the GLSL's declarations cannot be read */
};

/* Uniform types. */
enum { MCP_UINT = 1, MCP_INT = 2, MCP_FLOAT = 3, MCP_VEC3 = 4, MCP_VEC4 = 5, MCP_OTHER = 6 };

typedef struct mcp_kernel mcp_kernel;

int32_t mcp_abi_version(void);
const char* mcp_last_error(void);

/* 1 when the context cx_gl_load ran on can run kernels (GL 4.3), else 0. */
int32_t mcp_supported(void);

/* GL-free: whether `glsl` declares its inputs readably. What it takes, one per line - "local 64",
 * "buffer 0 meshes", "uniform vec4 6 planes" (6 = array length, 0 = none) - or NULL. Valid until the
 * thread's next call. */
const char* mcp_signature(const char* glsl);

/* Compiles and links; NULL when refused, with the driver's log in mcp_last_error. */
mcp_kernel* mcp_create(const char* name, const char* glsl);
void mcp_destroy(mcp_kernel* kernel);

/* The binding of a buffer, or MCP_ERR_ARG. */
int32_t mcp_buffer(const mcp_kernel* kernel, const char* name);

/* A uniform's slot for mcp_set_*, checked against its declared type and array length (0 = no array). */
int32_t mcp_uniform(const mcp_kernel* kernel, const char* name, int32_t type, int32_t array);

int32_t mcp_begin(mcp_kernel* kernel);
int32_t mcp_end(mcp_kernel* kernel);

/* Binds a buffer, or `size` bytes of it from `offset` (size 0 = all of it). */
int32_t mcp_bind(mcp_kernel* kernel, int32_t binding, uint32_t buffer, int64_t offset, int64_t size);

int32_t mcp_set_uint(mcp_kernel* kernel, int32_t slot, uint32_t value);
int32_t mcp_set_int(mcp_kernel* kernel, int32_t slot, int32_t value);
/* 1, 3 or 4 floats, or 4 per element of a vec4 array: as many as the uniform holds. */
int32_t mcp_set_floats(mcp_kernel* kernel, int32_t slot, const float* values, int32_t count);

/* Enough workgroups for `elements` threads; exactly `groups`; or the counts at `offset` in `buffer`. */
int32_t mcp_dispatch(mcp_kernel* kernel, int32_t elements);
int32_t mcp_dispatch_groups(mcp_kernel* kernel, int32_t groups);
int32_t mcp_dispatch_indirect(mcp_kernel* kernel, uint32_t buffer, int64_t offset);

#ifdef __cplusplus
}
#endif
