/**
 * The game's D3DX math, native.
 *
 * D3DX is the helper library linked into the game beside Xbox D3D: matrix
 * and vector math the engine calls thousands of times a frame (every
 * entity's transform, the camera, skinning). Translated from the Xbox's x87
 * code it was a few percent of the game thread; here it is plain C the
 * compiler vectorises. Each is listed in manual_functions.json. All are
 * stdcall and return their output pointer, which may be one of the inputs:
 * the result is built in a local first.
 *
 * Matrices are D3D's: 4x4 floats, row-major, vectors multiply on the left
 * (v' = v * M).
 */
#include <stdint.h>
#include <math.h>
#include <string.h>

#include "recomp/gen/recomp_types.h"

static const float *in_f(uint32_t va) { return (const float *)XBOX_PTR(va); }

static void out_f(uint32_t va, const float *v, int n)
{
    memcpy((void *)XBOX_PTR(va), v, (size_t)n * sizeof(float));
}

/* D3DXMATRIX *D3DXMatrixMultiply(D3DXMATRIX *out, const D3DXMATRIX *a,
 * const D3DXMATRIX *b) -- 0x00147CA9: out = a * b. */
void D3DXMatrixMultiply_00147CA9(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *a = in_f(MEM32(g_esp + 8)), *b = in_f(MEM32(g_esp + 12));
    float r[16];
    int i;
    for (i = 0; i < 4; i++) {
        const float a0 = a[i * 4], a1 = a[i * 4 + 1], a2 = a[i * 4 + 2], a3 = a[i * 4 + 3];
        r[i * 4 + 0] = a0 * b[0] + a1 * b[4] + a2 * b[8]  + a3 * b[12];
        r[i * 4 + 1] = a0 * b[1] + a1 * b[5] + a2 * b[9]  + a3 * b[13];
        r[i * 4 + 2] = a0 * b[2] + a1 * b[6] + a2 * b[10] + a3 * b[14];
        r[i * 4 + 3] = a0 * b[3] + a1 * b[7] + a2 * b[11] + a3 * b[15];
    }
    out_f(out, r, 16);
    g_eax = out;
    g_esp += 16;                                         /* ret 12 */
}

/* D3DXMATRIX *D3DXMatrixTranspose(D3DXMATRIX *out, const D3DXMATRIX *m) --
 * 0x00147A70. */
void D3DXMatrixTranspose_00147A70(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *m = in_f(MEM32(g_esp + 8));
    float r[16];
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            r[i * 4 + j] = m[j * 4 + i];
    out_f(out, r, 16);
    g_eax = out;
    g_esp += 12;                                         /* ret 8 */
}

/* D3DXVECTOR4 *D3DXVec4Transform(D3DXVECTOR4 *out, const D3DXVECTOR4 *v,
 * const D3DXMATRIX *m) -- 0x001479D7: out = v * m. */
void D3DXVec4Transform_001479D7(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *v = in_f(MEM32(g_esp + 8)), *m = in_f(MEM32(g_esp + 12));
    float r[4];
    int j;
    for (j = 0; j < 4; j++)
        r[j] = v[0] * m[j] + v[1] * m[4 + j] + v[2] * m[8 + j] + v[3] * m[12 + j];
    out_f(out, r, 4);
    g_eax = out;
    g_esp += 16;                                         /* ret 12 */
}

/* D3DXVECTOR4 *D3DXVec3Transform(D3DXVECTOR4 *out, const D3DXVECTOR3 *v,
 * const D3DXMATRIX *m) -- 0x001478ED: out = (v, 1) * m. */
void D3DXVec3Transform_001478ED(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *v = in_f(MEM32(g_esp + 8)), *m = in_f(MEM32(g_esp + 12));
    float r[4];
    int j;
    for (j = 0; j < 4; j++)
        r[j] = v[0] * m[j] + v[1] * m[4 + j] + v[2] * m[8 + j] + m[12 + j];
    out_f(out, r, 4);
    g_eax = out;
    g_esp += 16;                                         /* ret 12 */
}

/* D3DXVECTOR3 *D3DXVec3TransformNormal(D3DXVECTOR3 *out, const D3DXVECTOR3 *v,
 * const D3DXMATRIX *m) -- 0x00147978: out = (v, 0) * m. */
void D3DXVec3TransformNormal_00147978(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *v = in_f(MEM32(g_esp + 8)), *m = in_f(MEM32(g_esp + 12));
    float r[3];
    int j;
    for (j = 0; j < 3; j++)
        r[j] = v[0] * m[j] + v[1] * m[4 + j] + v[2] * m[8 + j];
    out_f(out, r, 3);
    g_eax = out;
    g_esp += 16;                                         /* ret 12 */
}

/* D3DXMATRIX *D3DXMatrixPerspectiveFovLH(D3DXMATRIX *out, FLOAT fovy,
 * FLOAT aspect, FLOAT zn, FLOAT zf) -- 0x00147ADD */
void D3DXMatrixPerspectiveFovLH_00147ADD(void)
{
    uint32_t out = MEM32(g_esp + 4);
    float fovy = MEMF(g_esp + 8), aspect = MEMF(g_esp + 12), zn = MEMF(g_esp + 16), zf = MEMF(g_esp + 20);
    float h = (float)(1.0 / tan((double)fovy * 0.5)), q = zf / (zf - zn), r[16] = { 0 };
    r[0] = h / aspect;
    r[5] = h;
    r[10] = q;
    r[11] = 1.0f;
    r[14] = -q * zn;
    out_f(out, r, 16);
    g_eax = out;
    g_esp += 24;                                         /* ret 20 */
}

/* D3DXMATRIX *D3DXMatrixLookAtLH(D3DXMATRIX *out, const D3DXVECTOR3 *eye,
 * const D3DXVECTOR3 *at, const D3DXVECTOR3 *up) -- 0x00147D8C */
void D3DXMatrixLookAtLH_00147D8C(void)
{
    uint32_t out = MEM32(g_esp + 4);
    const float *eye = in_f(MEM32(g_esp + 8)), *at = in_f(MEM32(g_esp + 12)), *up = in_f(MEM32(g_esp + 16));
    float z[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] }, x[3], y[3], n, r[16];
    n = (float)sqrt((double)(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]));
    if (n > 0.0f) { z[0] /= n; z[1] /= n; z[2] /= n; }
    x[0] = up[1] * z[2] - up[2] * z[1];
    x[1] = up[2] * z[0] - up[0] * z[2];
    x[2] = up[0] * z[1] - up[1] * z[0];
    n = (float)sqrt((double)(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]));
    if (n > 0.0f) { x[0] /= n; x[1] /= n; x[2] /= n; }
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    r[0] = x[0]; r[1] = y[0]; r[2] = z[0]; r[3] = 0.0f;
    r[4] = x[1]; r[5] = y[1]; r[6] = z[1]; r[7] = 0.0f;
    r[8] = x[2]; r[9] = y[2]; r[10] = z[2]; r[11] = 0.0f;
    r[12] = -(x[0] * eye[0] + x[1] * eye[1] + x[2] * eye[2]);
    r[13] = -(y[0] * eye[0] + y[1] * eye[1] + y[2] * eye[2]);
    r[14] = -(z[0] * eye[0] + z[1] * eye[1] + z[2] * eye[2]);
    r[15] = 1.0f;
    out_f(out, r, 16);
    g_eax = out;
    g_esp += 20;                                         /* ret 16 */
}
