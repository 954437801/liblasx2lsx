/* SPDX-License-Identifier: MIT
 *
 * vec/reclaim_race.c — 活线程 reclaim 竞态探针（复现现场 tctx 乒乓触发路径）
 *
 * 现场根因：is_tctx_owner_alive 把活线程 Media/TF 误判为死 → 互相 reclaim
 * 同一 tctx → 共享 rt 栈 → trap 恢复污染。误判发生在“另一线程首 trap 时
 * 对活线程做 alive 检查”的路径上（get_or_create_tctx → cands → alive）。
 *
 * 本探针复刻该路径（box30 可独立验证，不依赖 hdc）：
 *   线程 A（长驻）：高频 xvldi→xvstx→xvst 三连，持有 tctx，全程校验落点；
 *   线程 B（循环）：反复 clone 短命线程 C，C 首 trap 触发 get_or_create_tctx
 *                   → cands=[A 的节点] → is_tctx_owner_alive(A)。
 *
 * 判定：
 *   - dmesg 出现 tctx-reclaim 且 old_pid == A 的 tid → 误判实锤（FAIL 由
 *     A 侧落点破坏或 host 侧 dmesg 确认；此处校验 A 落点完整性）；
 *   - A 的 buf 被 clear/破坏（reclaim 会 clear_user 其 td，且共享后 C 的
 *     三连写落点可能撞 A 的 buf）→ FAIL('R')；
 *   - 全程 PASS → box30（6.6.0）无误判，强化 OHOS 现场特有结论。
 */
#include "probe_c.h"
#include "probe_thread.h"

#define ITERS 2048
#define STACK_QWORDS 1024
#define B_ROUNDS 64          /* B 创建 C 的次数 */
#define PAT(n) (0x1111000000000000ull | ((u64)(n) << 40) | 0xC0DE00000000ull | (n))

static u64 g_abuf[16] PROBE_ALIGN32;      /* A 的落点缓冲 */
static u64 g_cbuf[16] PROBE_ALIGN32;      /* C 独立缓冲：不能碰 g_abuf（与 A 校验竞态） */
u64 g_asnap[17];   /* 非 static：asm la.local 字面引用需全局符号 */
static u64 g_astack[STACK_QWORDS] PROBE_ALIGN32;
static u64 g_bstack[STACK_QWORDS] PROBE_ALIGN32;
static u64 g_cstack[STACK_QWORDS] PROBE_ALIGN32;
static volatile u32 g_a_done, g_b_done;
static volatile u32 g_c_done;             /* 已完成的 C 数，B 逐个等（防栈重叠） */
static volatile u32 g_a_err;
static volatile u32 g_spawn_err;
static volatile u32 g_a_tid;              /* A 的 tid，供 host 侧 dmesg 对照 */

/* ==== BEGIN fn=worker_a ==== */
static void worker_a(void *arg)
{
    u64 *buf = g_abuf;
    u64 *snap = g_asnap;
    u64 expect[17];
    unsigned k, i;

    expect[0] = (u64)(unsigned long)buf;
    expect[1] = (u64)(unsigned long)buf + 6;
    for (k = 2; k < 17; k++)
        expect[k] = PAT(k);

    for (i = 0; i < ITERS; i++) {
        for (k = 0; k < 16; k++)
            buf[k] = 0xAAAAAAAAAAAAAAAAull;   /* 重填基准：落点外应保持 0xAA */

        __asm__ volatile(
            "la.local $s0, g_asnap\n\t"
            "move   $a0, %0\n\t"
            "li.d   $s2, 6\n\t"
            "li.d   $a2, %c1\n\t"
            "li.d   $a3, %c2\n\t"
            "li.d   $a4, %c3\n\t"
            "li.d   $a5, %c4\n\t"
            "li.d   $a6, %c5\n\t"
            "li.d   $a7, %c6\n\t"
            "li.d   $t0, %c7\n\t"
            "li.d   $t1, %c8\n\t"
            "li.d   $t2, %c9\n\t"
            "li.d   $t3, %c10\n\t"
            "li.d   $t4, %c11\n\t"
            "li.d   $t5, %c12\n\t"
            "li.d   $t6, %c13\n\t"
            "li.d   $t7, %c14\n\t"
            "li.d   $t8, %c15\n\t"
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
            : "r"(buf),
              "i"(PAT(2)), "i"(PAT(3)), "i"(PAT(4)), "i"(PAT(5)),
              "i"(PAT(6)), "i"(PAT(7)), "i"(PAT(8)), "i"(PAT(9)),
              "i"(PAT(10)), "i"(PAT(11)), "i"(PAT(12)), "i"(PAT(13)),
              "i"(PAT(14)), "i"(PAT(15)), "i"(PAT(16))
            : "$a0", "$a1", "$a2", "$a3", "$a4", "$a5", "$a6", "$a7",
              "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8",
              "$s0", "$s2", "$xr0", "memory");

        for (k = 0; k < 17; k++) {
            if (g_asnap[k] != expect[k]) {
                g_a_err = 1;
                probe_fail('R', 1, k, expect[k], g_asnap[k]);
            }
        }
        /* 落点字节级校验（当轮重填后三连） */
        for (k = 0; k < 16; k++) {
            u64 word = buf[k];
            for (unsigned b = 0; b < 8; b++) {
                u64 addr = (u64)k * 8 + b;
                u8 want = (addr >= 6 && addr < 6 + 64) ? 0 : 0xaa;
                u8 got = (u8)(word >> (b * 8));
                if (got != want)
                    probe_fail('R', 2, k * 8 + b, want, got);
            }
        }
    }

    __sync_synchronize();
    g_a_done = 1;
    probe_thread_exit();
}
/* ==== END fn=worker_a ==== */

/* ==== BEGIN fn=worker_c ==== */
static void worker_c(void *arg)
{
    u64 *buf = g_cbuf;   /* 独立缓冲：C 的作用只是高频触发首 trap →
                          * get_or_create_tctx → alive(A) 检查路径 */
    unsigned k;

    for (k = 0; k < 16; k++)
        buf[k] = 0;
    __asm__ volatile(
        "move   $a0, %0\n\t"
        "li.d   $s2, 6\n\t"
        "add.d  $a1, $a0, $s2\n\t"
        "xvldi  $xr0, 0\n\t"
        "xvstx  $xr0, $a0, $s2\n\t"
        "xvst   $xr0, $a1, 32\n\t"
        :
        : "r"(buf)
        : "$a0", "$a1", "$a2", "$a3", "$a4", "$a5", "$a6", "$a7",
          "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8",
          "$s2", "$xr0", "memory");
    __sync_synchronize();
    g_c_done++;
    probe_thread_exit();
}
/* ==== END fn=worker_c ==== */

/* ==== BEGIN fn=worker_b ==== */
static void worker_b(void *arg)
{
    unsigned i;
    for (i = 0; i < B_ROUNDS; i++) {
        long r = probe_clone(worker_c, &g_cstack[STACK_QWORDS], (void *)(u64)i);
        if (r < 0) {
            g_spawn_err |= 1u;
            break;
        }
        /* 等本 C 完成再 clone 下一个（共用 g_cstack，防踩栈） */
        while (g_c_done < i + 1)
            probe_sched_yield();
    }
    __sync_synchronize();
    g_b_done = 1;
    probe_thread_exit();
}
/* ==== END fn=worker_b ==== */

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    long ra, rb;

    ra = probe_clone(worker_a, &g_astack[STACK_QWORDS], (void *)0);
    if (ra < 0)
        g_spawn_err |= 1u;
    else
        g_a_tid = (u32)ra;

    rb = probe_clone(worker_b, &g_bstack[STACK_QWORDS], (void *)1);
    if (rb < 0)
        g_spawn_err |= 2u;

    while (!g_a_done || !g_b_done)
        probe_sched_yield();
    __sync_synchronize();

    if (g_spawn_err)
        probe_fail('D', 0, 0xffff, 0, g_spawn_err);
    if (g_a_err)
        probe_fail('R', 3, 0, 0, g_a_err);
    return 0;
}
/* ==== END fn=probe ==== */
