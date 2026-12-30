/* SPDX-License-Identifier: MIT
 *
 * vec/regcap.c — LASX 三连前后 caller-saved 全景快照
 *
 * 背景：mt_trio 在 box30 上以 data_err 计数器（编译器分配到 $a4）跨
 * xvldi→xvstx→xvst 三连存活时被确定性污染为 0x400000，且 rmmod 后
 * 探针 SIGILL（box30 亦无 LASX 硬件）→ 污染由 lasx2lsx trap 恢复链造成。
 *
 * 本探针把全部 caller-saved（$a0-$a7、$t0-$t8）填入互异 pattern，
 * 执行与现场 libffmpeg 同构的三连后立即快照到 g_snap，逐寄存器比对：
 *   marks: kind='R' idx=寄存器序号(0..16) pre=期望 post=实际
 *   idx 0=$a0(语义 buf) 1=$a1(语义 buf+6) 2-7=$a2-$a7 8-16=$t0-$t8
 */
#include "probe_c.h"

/* 每寄存器互异 pattern：bit40+40 标识寄存器号 */
#define PAT(n) (0x1111000000000000ull | ((u64)(n) << 40) | 0xC0DE00000000ull | (n))

static u64 g_snap[17];
static u64 g_buf[16] PROBE_ALIGN32;

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    u64 *buf = g_buf;
    u64 *snap = g_snap;
    u64 expect[17];
    unsigned k;

    for (k = 0; k < 16; k++)
        buf[k] = 0;

    __asm__ volatile(
        /* 1. 语义寄存器就位（快照基址 → $s0，随后各寄存器填 pattern） */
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
        /* 2. 现场同构三连（libffmpeg 0x9e358-0x9e364） */
        "add.d  $a1, $a0, $s2\n\t"
        "xvldi  $xr0, 0\n\t"
        "xvstx  $xr0, $a0, $s2\n\t"
        "xvst   $xr0, $a1, 32\n\t"
        /* 3. 立即快照全部 caller-saved 到 g_snap（$s0=基址） */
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

    /* 期望值 */
    expect[0] = (u64)(unsigned long)buf;
    expect[1] = (u64)(unsigned long)buf + 6;
    for (k = 2; k < 17; k++)
        expect[k] = PAT(k + 0); /* a2..a7=PAT(2..7), t0..t8=PAT(8..16) */

    for (k = 0; k < 17; k++) {
        if (g_snap[k] != expect[k])
            probe_fail('R', 1, k, expect[k], g_snap[k]);
    }
    return 0;
}
/* ==== END fn=probe ==== */
