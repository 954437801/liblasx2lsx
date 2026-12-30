/* SPDX-License-Identifier: MIT
 *
 * vec/conv_fp.c — xvfcvtl.d.s / xvfcvth.d.s：低/高 4 个 float → 4 个 double
 * 说明：xvfcvt.s.d 是 3 操作数窄化形式（从 vj/vk 各取 2 个 double），语义易歧义，
 *       这里只测两个 2 操作数的加宽形式。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.5f, -2.25f, 3.75f, -0.5f, 7.0f, -8.5f, 0.125f, 1024.0f };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) A.s[i] = AS[i];

    /* 1: xvfcvtl.d.s —— 取 s[0],s[1],s[4],s[5] → double */
    { const unsigned idx[4] = {0, 1, 4, 5};
      for (unsigned i = 0; i < 4; i++) R.df[i] = (double)A.s[idx[i]]; }
    __asm__ volatile("xvld $xr0, %0, 0\n\txvfcvtl.d.s $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvfcvth.d.s —— 取 s[2],s[3],s[6],s[7] → double */
    { const unsigned idx[4] = {2, 3, 6, 7};
      for (unsigned i = 0; i < 4; i++) R.df[i] = (double)A.s[idx[i]]; }
    __asm__ volatile("xvld $xr0, %0, 0\n\txvfcvth.d.s $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    return 0;
}
