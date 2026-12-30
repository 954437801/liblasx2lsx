/* SPDX-License-Identifier: MIT
 *
 * vec/miss_xvmaddwod_d_wu_w.c — 缺失指令 xvmaddwod.d.wu.w 的接管探针（由 tmp/probes-missing/gen.sh 生成）
 * 只验证该指令能否被执行：PASS 表示已实现；rc=132 表示未接管（真实 SIGILL）。
 * 操作数形式：$xr2, $xr0, $xr1
 */
#include "probe_c.h"

static u64 A[4] PROBE_ALIGN32 = { 0x0123456789abcdefull, 0xfedcba9876543210ull, 0x1111222233334444ull, 0xaaaabbbbccccddddull };
static u64 B[4] PROBE_ALIGN32 = { 0x8888888888888888ull, 0x7777777777777777ull, 0x6666666666666666ull, 0x5555555555555555ull };
static u64 C[4] PROBE_ALIGN32;

int probe(void)
{
    __asm__ volatile(
        "xvld $xr0, %0, 0\n\t"
        "xvld $xr1, %1, 0\n\t"
        "xvld $xr3, %0, 0\n\t"
        "xvmaddwod.d.wu.w $xr2, $xr0, $xr1\n\t"
        "xvst $xr2, %2, 0\n\t"
        :: "r"(A), "r"(B), "r"(C) : "memory");
    return 0;
}
