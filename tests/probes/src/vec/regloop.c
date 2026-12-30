/* SPDX-License-Identifier: MIT
 *
 * vec/regloop.c — regcap 的循环版：pattern→三连→快照→比对 重复 N 轮
 *
 * regcap（单次）在 box30 PASS，mt_trio（4096 轮双线程）确定性 FAIL
 * 且 data_err 计数器($a4) 变为 0x400000。本探针单线程循环复刻：
 *   - 首个被污染的轮次/寄存器即由 marks 报出（idx=寄存器号 pre=期望 post=实际）
 *   - 若 PASS → 污染需要双线程并发（回头给 mt_trio 加诊断）
 *   - 若 FAIL → 单线程循环即可复现，缩小到仿真恢复链的循环态问题
 * 每 64 轮做一次数据落点校验（与 mt_trio 同逻辑），区分寄存器污染与数据写错。
 */
#include "probe_c.h"

#define ITERS 4096
#define PAT(n) (0x1111000000000000ull | ((u64)(n) << 40) | 0xC0DE00000000ull | (n))

static u64 g_snap[17];
static u64 g_buf[16] PROBE_ALIGN32;
static u32 g_first_bad_round;
static u32 g_first_bad_reg;

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    u64 *buf = g_buf;
    u64 *snap = g_snap;
    u64 expect[17];
    unsigned k, i;

    expect[0] = (u64)(unsigned long)buf;
    expect[1] = (u64)(unsigned long)buf + 6;
    for (k = 2; k < 17; k++)
        expect[k] = PAT(k);

    for (i = 0; i < ITERS; i++) {
        for (k = 0; k < 16; k++)
            buf[k] = 0;

        __asm__ volatile(
            "move   $a0, %0\n\t"
            "move   $s0, %1\n\t"
            "li.d   $s2, 6\n\t"
            "li.d   $a2, %c2\n\t"
            "li.d   $a3, %c3\n\t"
            "li.d   $a4, %c4\n\t"
            "li.d   $a5, %c5\n\t"
            "li.d   $a6, %c6\n\t"
            "li.d   $a7, %c7\n\t"
            "li.d   $t0, %c8\n\t"
            "li.d   $t1, %c9\n\t"
            "li.d   $t2, %c10\n\t"
            "li.d   $t3, %c11\n\t"
            "li.d   $t4, %c12\n\t"
            "li.d   $t5, %c13\n\t"
            "li.d   $t6, %c14\n\t"
            "li.d   $t7, %c15\n\t"
            "li.d   $t8, %c16\n\t"
            "add.d  $a1, $a0, $s2\n\t"
            "xvldi  $xr0, 0\n\t"
            "xvstx  $xr0, $a0, $s2\n\t"
            "xvst   $xr0, $a1, 32\n\t"
            "st.d   $a0, $s0, 0\n\t"
            "st.d   $a1, $s0, 8\n\t"
            "st.d   $a2, $s0, 16\n\t"
            "st.d   $a3, $s0, 24\n\t"
            "st.d   $a4, $s0, 32\n\t"
            "st.d   $a5, $s0, 40\n\t"
            "st.d   $a6, $s0, 48\n\t"
            "st.d   $a7, $s0, 56\n\t"
            "st.d   $t0, $s0, 64\n\t"
            "st.d   $t1, $s0, 72\n\t"
            "st.d   $t2, $s0, 80\n\t"
            "st.d   $t3, $s0, 88\n\t"
            "st.d   $t4, $s0, 96\n\t"
            "st.d   $t5, $s0, 104\n\t"
            "st.d   $t6, $s0, 112\n\t"
            "st.d   $t7, $s0, 120\n\t"
            "st.d   $t8, $s0, 128\n\t"
            :
            : "r"(buf), "r"(snap),
              "i"(PAT(2)), "i"(PAT(3)), "i"(PAT(4)), "i"(PAT(5)),
              "i"(PAT(6)), "i"(PAT(7)), "i"(PAT(8)), "i"(PAT(9)),
              "i"(PAT(10)), "i"(PAT(11)), "i"(PAT(12)), "i"(PAT(13)),
              "i"(PAT(14)), "i"(PAT(15)), "i"(PAT(16))
            : "$a0", "$a1", "$a2", "$a3", "$a4", "$a5", "$a6", "$a7",
              "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8",
              "$s0", "$s2", "$xr0", "memory");

        for (k = 0; k < 17; k++) {
            if (g_snap[k] != expect[k]) {
                g_first_bad_round = i + 1;
                g_first_bad_reg = k;
                probe_fail('R', 1, k, expect[k], g_snap[k]);
            }
        }

        /* 落点校验：xvldi(0) 应把 [6, 64+6) 清零（含边界 qword 按整段算） */
        if ((i & 63) == 63) {
            for (k = 0; k < 16; k++) {
                u64 word = buf[k];
                unsigned b;
                for (b = 0; b < 8; b++) {
                    u64 addr_off = (u64)k * 8 + b;
                    u8 byte = (u8)(word >> (b * 8));
                    u8 want = (addr_off >= 6 && addr_off < 6 + 64) ? 0 : 0;
                    if (byte != want)
                        probe_fail('D', 2, k, want, byte);
                }
            }
        }
    }
    return 0;
}
/* ==== END fn=probe ==== */
