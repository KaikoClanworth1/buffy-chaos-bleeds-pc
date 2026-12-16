/* The port's Direct3D 8 (buffy_d3d.c): what the game has set, for the native
 * renderer (buffy_native.c). Resources are the game's own headers, by their
 * address in its memory; 0 is none. */
#ifndef BUFFY_D3D_H
#define BUFFY_D3D_H
#include <stdint.h>

typedef struct {
    uint32_t texture[4];                    /* SetTexture: a stage's texture */
    uint32_t pixel_shader;                  /* SetPixelShader: 0 = the texture stages */
    uint32_t indices, index_base;           /* SetIndices */
    struct { uint32_t vb, stride; } stream[16];   /* SetStreamSource */
    uint32_t vertex_shader;                 /* SetVertexShader: the shader object (buffy_d3d.c), 0 none */
    uint32_t vs_handle, vp_start;           /* ... its handle or FVF code; where its program starts */
    int input_on;                           /* SetVertexShaderInputDirect in force: */
    struct { uint32_t stream, offset, format; } input_slot[16];
    struct { uint32_t vb, stride, offset; } input_stream[16];
    uint32_t input_streams;
    uint32_t back_buffer, depth_buffer;     /* the device's own surfaces (CreateDevice) */
    uint32_t swaps;                         /* frames shown */
    uint32_t render_target, depth;          /* SetRenderTarget: surfaces */
    float depth_scale;                      /* the depth buffer's largest value */
    uint32_t vp_x, vp_y, vp_w, vp_h;        /* SetViewport, kept inside the target */
    float vp_minz, vp_maxz;
    float clip[2][2];                       /* SetDepthClipPlanes: [fixed pipeline, programs][near, far] */
    uint32_t clip_set;                      /* ... 1: [0] set, 2: [1] set */
    float w_clip[2];                        /* the W-buffer depth range in force */
} BuffyD3D;

extern BuffyD3D g_d3d;

void buffy_d3d_set_render_target(uint32_t rt, uint32_t ds);
void buffy_d3d_set_viewport(uint32_t vp);
uint32_t buffy_d3d_swap(void);
void buffy_d3d_viewport_consts(float scale[4], float offset[4]);
void buffy_d3d_w_clip(float *mn, float *mx);

#endif
