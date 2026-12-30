/* SPDX-License-Identifier: MIT
 *
 * vec/arith_xvadd_w.c — xvadd.w：8 个 int32 逐元素相加（无饱和，按位环绕）
 * 参考值由 C 标量 uint32 加法自动算出；边界含 INT32_MAX / INT32_MIN 环绕。
 */
#include "probe_c.h"

static u32 A[8] PROBE_ALIGN32 = {
    1, 2, 3, 4, 0x7fffffffu, 0x80000000u, 0xffffffffu, 0,
};
static u32 B[8] PROBE_ALIGN32 = {
    10, 20, 30, 40, 1, 1, 1, 1,
};
static u32 C[8] PROBE_ALIGN32;
static u32 R[8] PROBE_ALIGN32;

int probe(void)
{
    for (unsigned i = 0; i < 8; i++)
        R[i] = (u32)(A[i] + B[i]);

    __asm__ volatile(
        "xvld  $xr0, %0, 0\n\t"
        "xvld  $xr1, %1, 0\n\t"
        "xvadd.w $xr2, $xr0, $xr1\n\t"
        "xvst  $xr2, %2, 0\n\t"
        :
        : "r"(A), "r"(B), "r"(C)
        : "memory");

    CHECK_QWORDS(1, C, R, 4, 8);
    return 0;
}
