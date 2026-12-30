/* SPDX-License-Identifier: MIT
 *
 * vec/fma_madd.c — xvfmadd.s/d（a*b+c）、xvfmsub.s（a*b-c）、xvfnmadd.d（-(a*b)-c）
 * 参考值用 __builtin_fma* 保证单次舍入，与 FMA 指令语义一致。
 * 注意 LoongArch 的 fnmadd 是 -(a*b)-c，与 IEEE 标准的 -(a*b)+c 不同。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, B PROBE_ALIGN32, C0 PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.5f, -2.25f, 3.0f, 0.5f, 7.0f, -8.0f, 1.0e3f, -1.0e-3f };
static const float BS[8] = { 2.0f,  4.0f,  -1.5f, 0.25f, 3.0f, 2.0f, 1.0e-3f, 1.0e3f };
static const float CS[8] = { 0.25f, 1.5f, -2.0f, 8.0f, -1.0f, 0.5f, 1.0f, -1.0f };
static const double AD[4] = { 1.5, -2.25, 1.0e200, -1.0e-200 };
static const double BD[4] = { 2.0,  4.0,  -1.0e-200, 1.0e200 };
static const double CD[4] = { 0.25, 1.5, 1.0, -1.0 };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) { A.s[i] = AS[i]; B.s[i] = BS[i]; C0.s[i] = CS[i]; }

    /* 1: xvfmadd.s — a*b+c */
    for (unsigned i = 0; i < 8; i++) R.s[i] = __builtin_fmaf(A.s[i], B.s[i], C0.s[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\txvld $xr2, %2, 0\n\t"
                     "xvfmadd.s $xr3, $xr0, $xr1, $xr2\n\txvst $xr3, %3, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C0.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvfmsub.s — a*b-c */
    for (unsigned i = 0; i < 8; i++) R.s[i] = __builtin_fmaf(A.s[i], B.s[i], -C0.s[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\txvld $xr2, %2, 0\n\t"
                     "xvfmsub.s $xr3, $xr0, $xr1, $xr2\n\txvst $xr3, %3, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C0.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) { A.df[i] = AD[i]; B.df[i] = BD[i]; C0.df[i] = CD[i]; }

    /* 3: xvfmadd.d — a*b+c */
    for (unsigned i = 0; i < 4; i++) R.df[i] = __builtin_fma(A.df[i], B.df[i], C0.df[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\txvld $xr2, %2, 0\n\t"
                     "xvfmadd.d $xr3, $xr0, $xr1, $xr2\n\txvst $xr3, %3, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C0.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.b, R.b, 4, 8);

    /* 4: xvfnmadd.d — LoongArch 定义为 -(a*b)-c（非 IEEE 的 +c） */
    for (unsigned i = 0; i < 4; i++) R.df[i] = __builtin_fma(-A.df[i], B.df[i], -C0.df[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\txvld $xr2, %2, 0\n\t"
                     "xvfnmadd.d $xr3, $xr0, $xr1, $xr2\n\txvst $xr3, %3, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C0.b), "r"(C.b) : "memory");
    CHECK_QWORDS(4, C.b, R.b, 4, 8);

    return 0;
}
