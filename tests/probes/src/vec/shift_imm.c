/* SPDX-License-Identifier: MIT
 *
 * vec/shift_imm.c — 立即数移位：xvslli.b/h、xvsrli.w、xvsrai.w、xvslli.d、xvsrli.b
 * xvsrai 为算术右移（源按有符号解释）；其余为逻辑移位（清零补齐）。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 19);
}

#define VEC_SHIFT(step, mn, imm)                                               \
    __asm__ volatile("xvld $xr0, %0, 0\n\t"                                    \
                     mn " $xr2, $xr0, " #imm "\n\t"                           \
                     "xvst $xr2, %1, 0\n\t"                                    \
                     :: "r"(A.b), "r"(C.b) : "memory")

int probe(void)
{
    fill(A.b, 32, 0x81);

    /* 1: xvslli.b 3 */
    for (unsigned i = 0; i < 32; i++) R.b[i] = (u8)(A.b[i] << 3);
    VEC_SHIFT(1, "xvslli.b", 3);
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvslli.h 5 */
    for (unsigned i = 0; i < 16; i++) R.h[i] = (u16)(A.h[i] << 5);
    VEC_SHIFT(2, "xvslli.h", 5);
    CHECK_QWORDS(2, C.h, R.h, 4, 8);

    /* 3: xvsrli.w 7（逻辑右移） */
    for (unsigned i = 0; i < 8; i++) R.w[i] = (u32)(A.w[i] >> 7);
    VEC_SHIFT(3, "xvsrli.w", 7);
    CHECK_QWORDS(3, C.w, R.w, 4, 8);

    /* 4: xvsrai.w 9（算术右移，源按 i32） */
    for (unsigned i = 0; i < 8; i++) R.w[i] = (u32)((i32)A.w[i] >> 9);
    VEC_SHIFT(4, "xvsrai.w", 9);
    CHECK_QWORDS(4, C.w, R.w, 4, 8);

    /* 5: xvslli.d 11 */
    for (unsigned i = 0; i < 4; i++) R.d[i] = (u64)(A.d[i] << 11);
    VEC_SHIFT(5, "xvslli.d", 11);
    CHECK_QWORDS(5, C.d, R.d, 4, 8);

    /* 6: xvsrli.b 2 */
    for (unsigned i = 0; i < 32; i++) R.b[i] = (u8)(A.b[i] >> 2);
    VEC_SHIFT(6, "xvsrli.b", 2);
    CHECK_QWORDS(6, C.b, R.b, 4, 8);

    return 0;
}
