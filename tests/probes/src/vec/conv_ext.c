/* SPDX-License-Identifier: MIT
 *
 * vec/conv_ext.c — xvexth.w.h / xvexth.d.w：带符号扩展的位宽提升
 * xvexth.w.h：xvh 符号扩展成 xvw；xvexth.d.w：xvw 符号扩展成 xvd。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 31);
}

int probe(void)
{
    fill(A.b, 32, 0x30);
    A.h[0] = 0x8000;   /* 负数边界 */
    A.h[1] = 0x7fff;
    A.w[0] = 0x80000000u;

    /* 1: xvexth.w.h —— 取每个 128 位半区的高 4 个 h 符号扩展 */
    for (unsigned i = 0; i < 4; i++) R.w[i] = (u32)(i32)(i16)A.h[4 + i];
    for (unsigned i = 0; i < 4; i++) R.w[4 + i] = (u32)(i32)(i16)A.h[12 + i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvexth.w.h $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvexth.d.w —— 取每个 128 位半区的高 2 个 w 符号扩展 */
    for (unsigned i = 0; i < 2; i++) R.d[i] = (u64)(i64)(i32)A.w[2 + i];
    for (unsigned i = 0; i < 2; i++) R.d[2 + i] = (u64)(i64)(i32)A.w[6 + i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvexth.d.w $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    return 0;
}
