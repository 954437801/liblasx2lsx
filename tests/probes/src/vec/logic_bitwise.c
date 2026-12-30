/* SPDX-License-Identifier: MIT
 *
 * vec/logic_bitwise.c — xvand.v / xvor.v / xvxor.v / xvnor.v / xvandn.v / xvorn.v
 * 全部为 256 位逐位运算，参考值按 u64 逐 dword 计算。
 * 注意 LoongArch 的不对称定义：andn = ~vj & vk，orn = vj | ~vk。
 */
#include "probe_c.h"

union vec { u8 b[32]; u16 h[16]; u32 w[8]; u64 d[4]; };

static union vec A PROBE_ALIGN32, B PROBE_ALIGN32, C PROBE_ALIGN32, R PROBE_ALIGN32;

static void fill(u8 *p, unsigned n, unsigned seed)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (u8)(seed ^ (i * 37));
}

#define VEC_LOGIC(step, mn, expr)                                              \
    __asm__ volatile("xvld $xr0, %0, 0\n\t"                                    \
                     "xvld $xr1, %1, 0\n\t"                                    \
                     mn " $xr2, $xr0, $xr1\n\t"                                \
                     "xvst $xr2, %2, 0\n\t"                                    \
                     :: "r"(A.b), "r"(B.b), "r"(C.b) : "memory");              \
    for (unsigned i = 0; i < 4; i++) { u64 _a = A.d[i], _b = B.d[i]; R.d[i] = (u64)(expr); } \
    CHECK_QWORDS(step, C.d, R.d, 4, 8)

int probe(void)
{
    fill(A.b, 32, 0x5a);
    fill(B.b, 32, 0xc3);

    VEC_LOGIC(1, "xvand.v", _a & _b);
    VEC_LOGIC(2, "xvor.v", _a | _b);
    VEC_LOGIC(3, "xvxor.v", _a ^ _b);
    VEC_LOGIC(4, "xvnor.v", ~(_a | _b));
    VEC_LOGIC(5, "xvandn.v", (~_a) & _b);
    VEC_LOGIC(6, "xvorn.v", _a | (~_b));

    return 0;
}
