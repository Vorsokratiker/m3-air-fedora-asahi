/* Block layouts, test data and CPU reference for the matrix-vector tests. Plain C. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

enum mv_type { MV_Q4_K, MV_Q6_K, MV_Q4_0, MV_Q8_0 };
typedef struct { uint16_t d, dmin; uint8_t scales[12], qs[128]; } blk_q4_k;
typedef struct { uint8_t ql[128], qh[64]; int8_t scales[16]; uint16_t d; } blk_q6_k;
typedef struct { uint16_t d; uint8_t qs[16]; } blk_q4_0;
typedef struct { uint16_t d; int8_t qs[32]; } blk_q8_0;

static inline int mv_block(enum mv_type t) { return t <= MV_Q6_K ? 256 : 32; }
static inline size_t mv_bytes(enum mv_type t)
{
   return t == MV_Q4_K ? sizeof(blk_q4_k) : t == MV_Q6_K ? sizeof(blk_q6_k) :
          t == MV_Q4_0 ? sizeof(blk_q4_0) : sizeof(blk_q8_0);
}

static inline float mv_h2f(uint16_t h)
{
   int e = (h >> 10) & 31, m = h & 1023;
   float v = e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24);
   return h & 0x8000 ? -v : v;
}

/* Random weights with small positive scales (no NaN or infinity). */
static inline void mv_fill(enum mv_type t, void *p, size_t blocks, uint64_t seed)
{
   size_t n = blocks * mv_bytes(t);
   uint64_t x = seed * 0x9E3779B97F4A7C15ull + 88172645463325252ull, *q = p;
   for (size_t i = 0; i < n / 8; i++) {
      x ^= x << 13; x ^= x >> 7; x ^= x << 17;
      q[i] = x;
   }
   memset((uint8_t *)p + n / 8 * 8, 5, n % 8);
   for (size_t i = 0; i < blocks; i++) {
      uint16_t d = 0x1000 + (uint16_t)(i * 37 % 1024), m = 0x1000 + (uint16_t)(i * 91 % 1024);
      if (t == MV_Q4_K) { ((blk_q4_k *)p)[i].d = d; ((blk_q4_k *)p)[i].dmin = m; }
      else if (t == MV_Q6_K) ((blk_q6_k *)p)[i].d = d;
      else if (t == MV_Q4_0) ((blk_q4_0 *)p)[i].d = d;
      else ((blk_q8_0 *)p)[i].d = d;
   }
}

/* One block to floats, as dequantize_row_* in ggml-quants.c. */
static inline void mv_dequant(enum mv_type t, const void *p, float *o)
{
   if (t == MV_Q4_K) {
      const blk_q4_k *b = p;
      float d = mv_h2f(b->d), m = mv_h2f(b->dmin);
      for (int j = 0; j < 8; j++) {
         const uint8_t *s = b->scales;
         int ls = j < 4 ? s[j] & 63 : (s[j + 4] & 15) | ((s[j - 4] >> 6) << 4);
         int lm = j < 4 ? s[j + 4] & 63 : (s[j + 4] >> 4) | ((s[j] >> 6) << 4);
         for (int i = 0; i < 32; i++)
            o[j * 32 + i] = d * ls * ((b->qs[j / 2 * 32 + i] >> (j % 2 * 4)) & 15) - m * lm;
      }
   } else if (t == MV_Q6_K) {
      const blk_q6_k *b = p;
      float d = mv_h2f(b->d);
      for (int i = 0; i < 256; i++) {
         int half = i / 128, part = i % 128 / 32, l = i % 32;
         int lo = (b->ql[half * 64 + part % 2 * 32 + l] >> (part / 2 * 4)) & 15;
         int hi = (b->qh[half * 32 + l] >> (part * 2)) & 3;
         o[i] = d * b->scales[i / 16] * ((lo | hi << 4) - 32);
      }
   } else if (t == MV_Q4_0) {
      const blk_q4_0 *b = p;
      for (int i = 0; i < 32; i++)
         o[i] = mv_h2f(b->d) * (((b->qs[i % 16] >> (i / 16 * 4)) & 15) - 8);
   } else {
      const blk_q8_0 *b = p;
      for (int i = 0; i < 32; i++)
         o[i] = mv_h2f(b->d) * b->qs[i];
   }
}

/* Largest error of rows [r0, r1) relative to the mean absolute result. */
static inline double mv_error(enum mv_type t, const void *w, const float *x, const float *got,
                              int cols, int r0, int r1)
{
   int B = mv_block(t), nb = cols / B;
   double worst = 0, mag = 0;
   float v[256];
   for (int r = r0; r < r1; r++) {
      double s = 0;
      for (int b = 0; b < nb; b++) {
         mv_dequant(t, (const uint8_t *)w + ((size_t)r * nb + b) * mv_bytes(t), v);
         for (int i = 0; i < B; i++)
            s += (double)v[i] * x[b * B + i];
      }
      mag += fabs(s);
      if (!(fabs(s - got[r]) <= worst))
         worst = fabs(s - got[r]);
   }
   return worst / (mag / (r1 - r0));
}
