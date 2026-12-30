/* SPDX-License-Identifier: MIT
 *
 * vec/mt_regcap.c — 双线程并发 pattern→三连→快照（mt_trio 形态 + regcap 观测）
 *
 * 已知：regcap/regloop（单线程）在 box30 全 PASS；mt_trio（双线程 4096 轮）
 * 确定性 FAIL 且 data_err 计数器($a4) 变为 0x400000。本探针复刻双线程
 * 并发形态，但每轮用互异 pattern 填充 caller-saved 并在三连后立即快照，
 * 以判定污染是否由并发引起、涉及哪些寄存器、值从何而来。
 *
 * marks: kind='R' idx=id*32+reg(0..16) pre=期望 post=实际
 *   reg 0=$a0(buf) 1=$a1(buf+6) 2-7=$a2-$a7 8-16=$t0-$t8
 */
#include "probe_c.h"
#include "probe_thread.h"

#define NT 2
#define ITERS 4096
#define STACK_QWORDS 1024
#define PAT(n) (0x1111000000000000ull | ((u64)(n) << 40) | 0xC0DE00000000ull | (n))

static u64 g_snap[NT][17];
static u64 g_buf[NT][16] PROBE_ALIGN32;
static u64 g_stack[NT][STACK_QWORDS] PROBE_ALIGN32;
static volatile u32 g_done[NT];
static volatile u32 g_spawn_err;
static volatile u32 g_bad_round[NT];
static volatile u32 g_bad_reg[NT];
static volatile u64 g_bad_expect[NT];
static volatile u64 g_bad_actual[NT];

/* ==== BEGIN fn=worker ==== */
static void worker(void *arg)
{
    unsigned id = (unsigned)(u64)arg;
    u64 *buf = g_buf[id];
    u64 *snap = g_snap[id];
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
            if (g_snap[id][k] != expect[k]) {
                g_bad_round[id] = i + 1;
                g_bad_reg[id] = k;
                g_bad_expect[id] = expect[k];
                g_bad_actual[id] = g_snap[id][k];
                __sync_synchronize();
                g_done[id] = 1;
                probe_thread_exit();
            }
        }
    }

    __sync_synchronize();
    g_done[id] = 1;
    probe_thread_exit();
}
/* ==== END fn=worker ==== */

#define SPAWN(id)                                                              \
    do {                                                                       \
        long _r = probe_clone(worker, &g_stack[id][STACK_QWORDS],              \
                              (void *)(u64)(id));                              \
        if (_r < 0) g_spawn_err |= 1u;                                         \
    } while (0)

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    SPAWN(0);
    SPAWN(1);

    while (g_done[0] + g_done[1] < NT)
        probe_sched_yield();
    __sync_synchronize();

    if (g_spawn_err)
        probe_fail('D', 0, 0xffff, 0, g_spawn_err);

    for (unsigned id = 0; id < NT; id++) {
        if (g_bad_round[id])
            probe_fail('R', 1, id * 32 + g_bad_reg[id],
                       g_bad_expect[id], g_bad_actual[id]);
    }
    return 0;
}
/* ==== END fn=probe ==== */
