/* SPDX-License-Identifier: MIT
 *
 * vec/perm_ilv.c — xvilvl.w / xvilvh.w / xvpackev.b / xvpickev.w
 * 语义：
 *   xvilvl.w  = [k0,j0,k1,j1, k4,j4,k5,j5]（每 128 位半区取低 2 个，k 在前）
 *   xvilvh.w  = [k2,j2,k3,j3, k6,j6,k7,j7]
 *   xvpackev.b= [k0,j0,k2,j2,...]（每 128 位半区 8 对，k 在偶字节）
 *   xvpickev.w= [k0,k2,j0,j2, k4,k6,j4,j6]
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed + i * 3);
}

int probe(void)
{
    fill(A.b, 32, 1);
    fill(B.b, 32, 100);

    /* 1: xvilvl.w —— 每 128 位半区取低 2 个，k 在前 */
    R.w[0] = B.w[0]; R.w[1] = A.w[0]; R.w[2] = B.w[1]; R.w[3] = A.w[1];
    R.w[4] = B.w[4]; R.w[5] = A.w[4]; R.w[6] = B.w[5]; R.w[7] = A.w[5];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvilvl.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(1, C.b, R.b, 4, 8);

    /* 2: xvilvh.w —— 每 128 位半区取高 2 个，k 在前 */
    R.w[0] = B.w[2]; R.w[1] = A.w[2]; R.w[2] = B.w[3]; R.w[3] = A.w[3];
    R.w[4] = B.w[6]; R.w[5] = A.w[6]; R.w[6] = B.w[7]; R.w[7] = A.w[7];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvilvh.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(2, C.b, R.b, 4, 8);

    /* 3: xvpackev.b —— 每 128 位半区 8 对，k 在偶字节 */
    for (unsigned h = 0; h < 2; h++)
        for (unsigned i = 0; i < 8; i++) {
            R.b[h * 16 + i * 2]     = B.b[h * 16 + i * 2];
            R.b[h * 16 + i * 2 + 1] = A.b[h * 16 + i * 2];
        }
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvpackev.b $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(3, C.b, R.b, 4, 8);

    /* 4: xvpickev.w —— [k0,k2,j0,j2, k4,k6,j4,j6] */
    R.w[0] = B.w[0]; R.w[1] = B.w[2]; R.w[2] = A.w[0]; R.w[3] = A.w[2];
    R.w[4] = B.w[4]; R.w[5] = B.w[6]; R.w[6] = A.w[4]; R.w[7] = A.w[6];
    __asm__ volatile("xvld $xr0, %0, 0\n\txvld $xr1, %1, 0\n\t"
                     "xvpickev.w $xr2, $xr0, $xr1\n\txvst $xr2, %2, 0\n\t"
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");
    CHECK_QWORDS(4, C.b, R.b, 4, 8);

    return 0;
}
