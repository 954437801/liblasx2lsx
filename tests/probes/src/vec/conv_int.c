/* SPDX-License-Identifier: MIT
 *
 * vec/conv_int.c — xvftintrz.w.s / xvftintrz.l.d / xvffint.d.l
 * xvftintrz.* 向零截断；xvffint.d.l 为 i64→double（就近舍入）。C 的整数↔浮点转换同语义。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u32 w[8]; i32 iw[8]; i64 id[4]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.75f, -2.25f, 3.9f, -0.5f, 100.5f, -100.5f, 0.0f, 2147483520.0f };
static const double AD[4] = { 1.9, -2.9, 1.0e15, -1.0e15 };
static const i64 AI[4] = { 1234567890123, -9876543210987, 1, -1 };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) A.s[i] = AS[i];

    /* 1: xvftintrz.w.s —— 向零截断到 i32 */
    for (unsigned i = 0; i < 8; i++) R.iw[i] = (i32)A.s[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvftintrz.w.s $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) A.df[i] = AD[i];

    /* 2: xvftintrz.l.d —— 向零截断到 i64 */
    for (unsigned i = 0; i < 4; i++) R.id[i] = (i64)A.df[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvftintrz.l.d $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) A.id[i] = AI[i];

    /* 3: xvffint.d.l —— i64 转 double */
    for (unsigned i = 0; i < 4; i++) R.df[i] = (double)A.id[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvffint.d.l $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.b, R.b, 4, 8);

    return 0;
}
