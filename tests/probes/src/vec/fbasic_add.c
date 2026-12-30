/* SPDX-License-Identifier: MIT
 *
 * vec/fbasic_add.c — xvfadd.s / xvfadd.d：逐 lane IEEE754 浮点加
 * 参考值用 C 标量 float/double 加法（同一 FPU，同舍入模式）计算。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.5f, -2.25f, 0.0f, 3.75f, 1.0e6f, -1.0e-6f, 100.5f, -0.5f };
static const float BS[8] = { 2.5f,  2.25f, -0.0f, 4.25f, -1.0e6f, 1.0e-6f, 0.25f,  0.5f };
static const double AD[4] = { 1.5, -2.25, 1.0e300, -1.0e-300 };
static const double BD[4] = { 2.5,  2.25, 1.0e300,  1.0e-300 };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) { A.s[i] = AS[i]; B.s[i] = BS[i]; }
    for (unsigned i = 0; i < 8; i++) R.s[i] = A.s[i] + B.s[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvfadd.s $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) { A.df[i] = AD[i]; B.df[i] = BD[i]; }
    for (unsigned i = 0; i < 4; i++) R.df[i] = A.df[i] + B.df[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvfadd.d $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    return 0;
}
