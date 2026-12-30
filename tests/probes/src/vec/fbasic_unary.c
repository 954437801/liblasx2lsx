/* SPDX-License-Identifier: MIT
 *
 * vec/fbasic_unary.c — xvfsqrt.s / xvfsqrt.d：逐 lane 浮点平方根
 * 说明：LASX 没有浮点 neg/abs 单操作数指令（取反/绝对值走位操作），故只测 sqrt。
 * 参考值用 __builtin_sqrtf/sqrt（硬件 fsqrt），输入取非负数。
 */
#include "probe_c.h"

union fvec { float s[8]; double df[4]; u64 d[4]; u8 b[32]; };

static union fvec A PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static const float AS[8] = { 1.0f, 4.0f, 9.0f, 16.0f, 2.0f, 0.25f, 1.0e4f, 1.0e-4f };
static const double AD[4] = { 2.0, 1024.0, 1.0e100, 0.0001 };

int probe(void)
{
    for (unsigned i = 0; i < 8; i++) A.s[i] = AS[i];

    /* 1: xvfsqrt.s */
    for (unsigned i = 0; i < 8; i++) R.s[i] = __builtin_sqrtf(A.s[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvfsqrt.s $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    for (unsigned i = 0; i < 4; i++) A.df[i] = AD[i];

    /* 2: xvfsqrt.d */
    for (unsigned i = 0; i < 4; i++) R.df[i] = __builtin_sqrt(A.df[i]);
    __asm__ volatile("xvld $xr0, %0, 0\n\txvfsqrt.d $xr2, $xr0\n\txvst $xr2, %1, 0\n\t"
                     :: "r"(A.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    return 0;
}
