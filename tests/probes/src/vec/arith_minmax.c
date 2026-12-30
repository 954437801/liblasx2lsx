/* SPDX-License-Identifier: MIT
 *
 * vec/arith_minmax.c — xvmax.b(有符号) / xvmin.hu(无符号) / xvmaxi.w / xvmini.d / xvneg.b
 * 语义：max/min 按位宽的有/无符号比较取极值；xvneg.b 取二进制补码相反数。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 29);
}

int probe(void)
{
    fill(A.b, 32, 0x40);
    fill(B.b, 32, 0xc0);
    A.b[0] = 0x7f; B.b[0] = 0x80;   /* 有符号边界 */
    A.w[0] = 0x80000000u; B.w[0] = 0x7fffffffu;
    A.d[0] = 0x8000000000000000ul;

    /* 1: xvmax.b（有符号） */
    for (unsigned i = 0; i < 32; i++) R.b[i] = ((i8)A.b[i] > (i8)B.b[i]) ? A.b[i] : B.b[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmax.b $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvmin.hu（无符号） */
    for (unsigned i = 0; i < 16; i++) R.h[i] = (A.h[i] < B.h[i]) ? A.h[i] : B.h[i];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvmin.hu $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.h, R.h, 4, 8);

    /* 3: xvmaxi.w -5（有符号立即数比较取大） */
    for (unsigned i = 0; i < 8; i++) R.w[i] = ((i32)A.w[i] > -5) ? A.w[i] : 0xfffffffb;
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvmaxi.w $xr2, $xr0, -5\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.w, R.w, 4, 8);

    /* 4: xvmini.d 3（有符号立即数比较取小） */
    for (unsigned i = 0; i < 4; i++) R.d[i] = ((i64)A.d[i] < 3) ? A.d[i] : 3;
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvmini.d $xr2, $xr0, 3\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(4, C.d, R.d, 4, 8);

    /* 5: xvneg.b（取负，二进制补码环绕） */
    for (unsigned i = 0; i < 32; i++) R.b[i] = (u8)(0 - A.b[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvneg.b $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(5, C.b, R.b, 4, 8);

    return 0;
}
