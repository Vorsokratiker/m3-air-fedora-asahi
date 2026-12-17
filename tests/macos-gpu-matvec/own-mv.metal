// own-mv.metal: our Linux q4_K matrix-vector kernel in Metal, plus read speed
// and instruction rate loops. The same loops exist in OpenCL (tests/opencl/gpubw.c, oprate.c).
#include <metal_stdlib>
using namespace metal;

struct MvArgs { int cols, rows; };

// Same structure as kernel_mul_mv_q4_K_f32_flat (llama.cpp patch, GGML_OPENCL_SG32).
// MODE 0: complete. 1: no weight, scale or activation loads. 2: all loads, hardly any arithmetic.
template <int MODE>
void own_q4k(device const uint *Q0, device const uint *SC, device const half *D, device const half *DM,
             device const float *x, device float *out, constant MvArgs &a, uint gid, uint lane)
{
   const int hl = lane / 16, ix = (lane / 8) % 2, it = lane % 8, n = it / 2, hf = it % 2;
   const int nb = a.cols / 256;
   const int group_row = int(gid) * 8, first_row = group_row + hl * 4;
   const uint blk = nb, b0 = first_row * nb;
   device const float *y = x + n * 64 + hf * 16;
   device const uint *Q = Q0 + n * 8 + hf * 4;
   const uint sh0 = ((2 * n) % 4) * 8;
   float sumf[4] = {0.0f, 0.0f, 0.0f, 0.0f};
   for (int ib = ix; ib < nb; ib += 2) {
      float4 l[4], h[4];
      device const packed_float4 *yb = (device const packed_float4 *)(y + ib * 256);
#pragma clang loop unroll(full)
      for (int i = 0; i < 4; i++) {
         l[i] = MODE == 1 ? float4(lane + ib + i) : float4(yb[i]);
         h[i] = MODE == 1 ? float4(lane + ib * 3 + i) : float4(yb[8 + i]);
      }
      const float sl = dot(l[0] + l[1] + l[2] + l[3], float4(1.0f));
      const float shh = dot(h[0] + h[1] + h[2] + h[3], float4(1.0f));
      const float4 kl = float4(1.0f, 1.0f / 256, 1.0f / 65536, 1.0f / 16777216), kh = kl * (1.0f / 16);
#pragma clang loop unroll(full)
      for (int i = 0; i < 4; i++) {
         l[i] *= kl;
         h[i] *= kh;
      }
#pragma clang loop unroll(full)
      for (int r = 0; r < 4; r++) {
         if (first_row + r < a.rows) {
            const uint bi = b0 + r * blk + ib;
            uint4 q;
            uint3 s;
            float d, dm;
            if (MODE == 1) {
               q = uint4(bi * 0x1234567u, bi ^ lane, bi + lane, bi * 0x7654321u);
               s = uint3(bi, bi ^ 0x55u, bi + 77u) >> sh0;
               d = bi;
               dm = lane;
            } else {
               q = uint4(*(device const packed_uint4 *)(Q + bi * 32));
               s = uint3(*(device const packed_uint3 *)(SC + bi * 3)) >> sh0;
               d = D[bi];
               dm = DM[bi];
            }
            if (MODE == 2) {
               sumf[r] += as_type<float>((q.x ^ q.y ^ q.z ^ q.w ^ s.x ^ s.y ^ s.z) & 0x3fffffffu) + d + dm + sl + shh;
               continue;
            }
            const uint4 ml = uint4(0x0Fu, 0x0F00u, 0x0F0000u, 0x0F000000u), mh = ml << 4;
            float al = 0, ah = 0;
#pragma clang loop unroll(full)
            for (int i = 0; i < 4; i++) {
               al += dot(l[i], float4(uint4(q[i]) & ml));
               ah += dot(h[i], float4(uint4(q[i]) & mh));
            }
            const uint sc = n < 2 ? (s.x & 0x3F3Fu) : ((s.z & 0x0F0Fu) | ((s.x & 0xC0C0u) >> 2));
            const uint mi = n < 2 ? (s.y & 0x3F3Fu) : (((s.z >> 4) & 0x0F0Fu) | ((s.y & 0xC0C0u) >> 2));
            sumf[r] += d * (al * float(sc & 0xFFu) + ah * float((sc >> 8) & 0xFFu)) -
                       dm * (sl * float(mi & 0xFFu) + shh * float((mi >> 8) & 0xFFu));
         }
      }
   }
#pragma clang loop unroll(full)
   for (int r = 0; r < 4; r++) {
      const float t0 = simd_sum(hl == 0 ? sumf[r] : 0.0f), t1 = simd_sum(hl == 1 ? sumf[r] : 0.0f);
      if (lane == 0) {
         if (group_row + r < a.rows)
            out[group_row + r] = t0;
         if (group_row + 4 + r < a.rows)
            out[group_row + 4 + r] = t1;
      }
   }
}

#define OWN(name, mode)                                                                                     \
   kernel void name(device const uint *Q [[buffer(0)]], device const uint *SC [[buffer(1)]],                \
                    device const half *D [[buffer(2)]], device const half *DM [[buffer(3)]],                \
                    device const float *x [[buffer(4)]], device float *out [[buffer(5)]],                   \
                    constant MvArgs &a [[buffer(6)]], uint gid [[threadgroup_position_in_grid]],            \
                    uint lane [[thread_index_in_simdgroup]])                                                \
   {                                                                                                        \
      own_q4k<mode>(Q, SC, D, DM, x, out, a, gid, lane);                                                    \
   }
OWN(own_q4_K, 0)
OWN(own_q4_K_noload, 1)
OWN(own_q4_K_loadonly, 2)

// An empty launch
kernel void empty(device uint *o [[buffer(0)]], uint g [[thread_position_in_grid]])
{
   if (g == 0xffffffffu)
      o[0] = g;
}

// Read speed: each SIMD group reads its own block of BYTES bytes.
#define END uint t = s.x ^ s.y ^ s.z ^ s.w; if (t == 0x12345u) o[g & 1023u] = t;
#define BW(name, BYTES, BODY)                                                                               \
   kernel void name(device const uint4 *a [[buffer(0)]], device uint *o [[buffer(1)]],                      \
                    uint g [[thread_position_in_grid]])                                                     \
   {                                                                                                        \
      uint l = g & 31u;                                                                                     \
      device const uint4 *b = a + (g >> 5) * (BYTES / 16);                                                  \
      uint4 s = uint4(0);                                                                                   \
      BODY END                                                                                              \
   }
BW(bw_blk8k, 8192, for (uint j = 0; j < 16; j += 4) { s ^= b[j * 32 + l]; s ^= b[j * 32 + 32 + l]; s ^= b[j * 32 + 64 + l]; s ^= b[j * 32 + 96 + l]; })
BW(bw_blk64k, 65536, for (uint j = 0; j < 128; j += 4) { s ^= b[j * 32 + l]; s ^= b[j * 32 + 32 + l]; s ^= b[j * 32 + 64 + l]; s ^= b[j * 32 + 96 + l]; })
BW(bw_par8k, 8192, for (uint j = 0; j < 16; j += 8) { uint4 x0 = b[j * 32 + l]; uint4 x1 = b[j * 32 + 32 + l]; uint4 x2 = b[j * 32 + 64 + l]; uint4 x3 = b[j * 32 + 96 + l]; uint4 x4 = b[j * 32 + 128 + l]; uint4 x5 = b[j * 32 + 160 + l]; uint4 x6 = b[j * 32 + 192 + l]; uint4 x7 = b[j * 32 + 224 + l]; s ^= x0 ^ x1 ^ x2 ^ x3 ^ x4 ^ x5 ^ x6 ^ x7; })
BW(bw_lane64, 16384, for (uint j = 0; j < 8; j++) { uint4 x0 = b[j * 128 + l * 4]; uint4 x1 = b[j * 128 + l * 4 + 1]; uint4 x2 = b[j * 128 + l * 4 + 2]; uint4 x3 = b[j * 128 + l * 4 + 3]; s ^= x0 ^ x1 ^ x2 ^ x3; })

// Instruction rates: 4 independent chains, 64 steps per loop round.
struct OpArgs { float m, n; uint u5, u6, u7, sh; int rounds; };
#define S4(ST) ST(0) ST(1) ST(2) ST(3)
#define S16(ST) S4(ST) S4(ST) S4(ST) S4(ST)
#define S64(ST) S16(ST) S16(ST) S16(ST) S16(ST)
#define OP(name, ST)                                                                                        \
   kernel void name(device uint *o [[buffer(0)]], constant OpArgs &a [[buffer(1)]],                         \
                    uint g [[thread_position_in_grid]])                                                     \
   {                                                                                                        \
      float m = a.m + float(g), n1 = a.n + float(g);                                                        \
      uint u5 = a.u5 ^ (g * 11u), u6 = a.u6 ^ g, u7 = a.u7 ^ (g * 9u), sh = a.sh;                           \
      uint u0 = g, u1 = g * 3u, u2 = g * 5u, u3 = g * 7u;                                                   \
      float f0 = g, f1 = g + 1u, f2 = g + 2u, f3 = g + 3u;                                                  \
      for (int i = 0; i < a.rounds; i++) { S64(ST) }                                                        \
      uint t = u0 ^ u1 ^ u2 ^ u3 ^ as_type<uint>(f0 + f1 + f2 + f3 + m + n1) ^ u5 ^ u6 ^ u7 ^ sh;           \
      if (t == 0x12345u)                                                                                    \
         o[g & 1023u] = t;                                                                                  \
   }
#define ST_FMA(i) f##i = fma(f##i, m, n1);
#define ST_LOGIC(i) u##i = (u##i & u7) | u6;
#define ST_IADD(i) u##i = (u##i + u6) ^ u7;
#define ST_SHIFT(i) u##i = (u##i << 3) ^ u6;
#define ST_IMUL(i) u##i = u##i * u6 + u7;
#define ST_CVT(i) u##i ^= u6; f##i += float(u##i);
#define ST_WEIGHT(i) f##i = fma(float(u##i & u7), m, f##i); u##i += u6;
OP(op_fma, ST_FMA)
OP(op_logic, ST_LOGIC)
OP(op_iadd, ST_IADD)
OP(op_shift, ST_SHIFT)
OP(op_imul, ST_IMUL)
OP(op_convert, ST_CVT)
OP(op_weight, ST_WEIGHT)
