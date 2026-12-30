/* SPDX-License-Identifier: MIT
 *
 * vec/fcmp_basic.c — xvfcmp.ceq.s / xvfcmp.clt.d / xvfcmp.cun.s
 * 结果：条件成立时该 lane 全 1（0xFFFFFFFF），否则全 0。
 * cun = unordered（任一操作数为 NaN 时成立）。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u32 w[8]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.5f, -2.25f, 3.0f, -8.0f, 7.0f, 0.0f, 1.0e10f, -1.0e10f };
static const float BS[8] = { 1.5f,  2.25f, -3.0f, 8.0f, 7.0f, -0.0f, -1.0e10f, 1.0e10f };
static const double AD[4] = { 1.5, -2.25, 1.0e300, -1.0e-300 };
static const double BD[4] = { 2.5, -2.25, -1.0e300, 1.0e-300 };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) { A.s[i] = AS[i]; B.s[i] = BS[i]; }

    /* 1: xvfcmp.ceq.s */
    for (unsigned i = 0; i < 8; i++) R.w[i] = (A.s[i] == B.s[i]) ? 0xffffffffu : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvfcmp.ceq.s $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) { A.df[i] = AD[i]; B.df[i] = BD[i]; }

    /* 2: xvfcmp.clt.d */
    for (unsigned i = 0; i < 4; i++) R.d[i] = (A.df[i] < B.df[i]) ? ~0ul : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvfcmp.clt.d $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    /* 3: xvfcmp.cun.s — 第 0 lane 注入 NaN */
    for (unsigned i = 0; i < 8; i++) { A.s[i] = AS[i]; B.s[i] = BS[i]; }
    A.s[0] = __builtin_nanf("");
    for (unsigned i = 0; i < 8; i++)
        R.w[i] = (A.s[i] != A.s[i] || B.s[i] != B.s[i]) ? 0xffffffffu : 0;
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvfcmp.cun.s $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.b, R.b, 4, 8);

    return 0;
}
