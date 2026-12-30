/* SPDX-License-Identifier: MIT
 *
 * vec/arith_mul.c — xvmul.h/w/d（取低半）+ xvmuh.hu/wu（无符号取高半）
 * 语义：xvmul.* 取乘积低位；xvmuh.* 取无符号乘积高位（.h 高 16 / .w 高 32）。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 11);
}

int probe(void)
{
    fill(A.b, 32, 3);
    fill(B.b, 32, 41);
    /* 边界：最大正/负值参与乘法 */
    A.h[0] = 0x7fff; B.h[0] = 0x7fff;
    A.h[1] = 0x8000; B.h[1] = 0x8000;

    /* 1: xvmul.h — 有符号 16 位乘取低 16 位 */
    for (unsigned i = 0; i < 16; i++)
        R.h[i] = (u16)((i32)(i16)A.h[i] * (i32)(i16)B.h[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmul.h $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.h, R.h, 4, 8);

    /* 2: xvmul.w — 32 位乘取低 32 位 */
    for (unsigned i = 0; i < 8; i++)
        R.w[i] = (u32)((u64)A.w[i] * (u64)B.w[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmul.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.w, R.w, 4, 8);

    /* 3: xvmul.d — 64 位乘取低 64 位（无符号环绕） */
    for (unsigned i = 0; i < 4; i++)
        R.d[i] = (u64)A.d[i] * (u64)B.d[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmul.d $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.d, R.d, 4, 8);

    /* 4: xvmuh.hu — 无符号 16 位乘取高 16 位 */
    for (unsigned i = 0; i < 16; i++)
        R.h[i] = (u16)(((u32)A.h[i] * (u32)B.h[i]) >> 16);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmuh.hu $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(4, C.h, R.h, 4, 8);

    /* 5: xvmuh.wu — 无符号 32 位乘取高 32 位 */
    for (unsigned i = 0; i < 8; i++)
        R.w[i] = (u32)(((u64)A.w[i] * (u64)B.w[i]) >> 32);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmuh.wu $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(5, C.w, R.w, 4, 8);

    return 0;
}
