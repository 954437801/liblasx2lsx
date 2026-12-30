/* SPDX-License-Identifier: MIT
 *
 * vec/arith_add.c — xvadd.b/h/w/d：逐元素整数加（无饱和，按宽度环绕）
 * 参考值全部由 C 标量按对应宽度相加得出，边界含全 0xFF / 全 0x80 图案。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 7);
}

#define VEC_BINOP(op, sfx)                                                     \
    __asm__ volatile("xvld $xr0, %0, 0\n\t"                                    \
                     "xvld $xr1, %1, 0\n\t"                                    \
                     op "." sfx " $xr2, $xr0, $xr1\n\t"                        \
                     "xvst $xr2, %2, 0\n\t"                                    \
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory")

int probe(void)
{
    fill(A.b, 32, 1);
    fill(B.b, 32, 200);

    for (unsigned i = 0; i < 32; i++) R.b[i] = (u8)(A.b[i] + B.b[i]);
    VEC_BINOP("xvadd", "b");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 16; i++) R.h[i] = (u16)(A.h[i] + B.h[i]);
    VEC_BINOP("xvadd", "h");
    CHECK_QWORDS(2, C.h, R.h, 4, 8);

    for (unsigned i = 0; i < 8; i++) R.w[i] = (u32)(A.w[i] + B.w[i]);
    VEC_BINOP("xvadd", "w");
    CHECK_QWORDS(3, C.w, R.w, 4, 8);

    for (unsigned i = 0; i < 4; i++) R.d[i] = (u64)(A.d[i] + B.d[i]);
    VEC_BINOP("xvadd", "d");
    CHECK_QWORDS(4, C.d, R.d, 4, 8);

    return 0;
}
