/* SPDX-License-Identifier: MIT
 *
 * vec/cmp_basic.c — xvseq.b / xvseq.w / xvslt.w / xvsle.hu / xvseqi.b / xvslti.w
 * 结果语义：比较成立时该 lane 全 1（按位宽 0xFF/0xFFFF/0xFFFFFFFF），否则 0。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 23);
}

int probe(void)
{
    fill(A.b, 32, 0x10);
    fill(B.b, 32, 0x50);
    /* 制造相等/不等、小于/不小于两种分支 */
    B.b[0] = A.b[0];
    B.b[7] = A.b[7];
    A.w[0] = 5;      B.w[0] = 9;
    A.w[1] = 0x80000000u; B.w[1] = 1;
    A.h[0] = 3;      B.h[0] = 3;
    A.b[3] = 15;     A.b[9] = 15;   /* xvseqi.b 立即数为 si5（-16..15） */

    /* 1: xvseq.b */
    for (unsigned i = 0; i < 32; i++) R.b[i] = (A.b[i] == B.b[i]) ? 0xff : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvseq.b $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvseq.w */
    for (unsigned i = 0; i < 8; i++) R.w[i] = (A.w[i] == B.w[i]) ? 0xffffffffu : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvseq.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.w, R.w, 4, 8);

    /* 3: xvslt.w（有符号） */
    for (unsigned i = 0; i < 8; i++)
        R.w[i] = ((i32)A.w[i] < (i32)B.w[i]) ? 0xffffffffu : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvslt.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.w, R.w, 4, 8);

    /* 4: xvsle.hu（无符号） */
    for (unsigned i = 0; i < 16; i++)
        R.h[i] = (A.h[i] <= B.h[i]) ? 0xffff : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvsle.hu $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(4, C.h, R.h, 4, 8);

    /* 5: xvseqi.b 15 */
    for (unsigned i = 0; i < 32; i++) R.b[i] = (A.b[i] == 15) ? 0xff : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvseqi.b $xr2, $xr0, 15\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(5, C.b, R.b, 4, 8);

    /* 6: xvslti.w 8（有符号，与立即数 8 比较） */
    for (unsigned i = 0; i < 8; i++) R.w[i] = ((i32)A.w[i] < 8) ? 0xffffffffu : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvslti.w $xr2, $xr0, 8\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(6, C.w, R.w, 4, 8);

    return 0;
}
