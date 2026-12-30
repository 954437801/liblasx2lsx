/* SPDX-License-Identifier: MIT
 *
 * vec/mt_trio.c — 双长驻线程高频并发 xvldi→xvstx→xvst 三连（复刻现场崩溃序列）
 *
 * 现场 av_packet_ref+0x140 形态（libffmpeg）：
 *   ld.d  $a0, buf
 *   add.d $a1, $a0, $s2    # a1 = buf + off
 *   xvldi $xr0, 0
 *   xvstx $xr0, $a0, $s2   # [buf+off]        （基址 a0 正常 → 不崩）
 *   xvst  $xr0, $a1, 32    # [buf+off+32]     （崩溃指令；a1 被污染成 6 时写 [0x26]）
 *
 * 两个长驻线程（复刻现场 Media / ThreadPoolForeg）高频并发执行该序列，
 * 每轮校验 add.d 结果 a1 == buf+off：tctx 乒乓共享 rt 栈会覆盖 tf.gpr，
 * 使下一 trap 恢复出错误 a1 —— 该探针即其最小复现。
 *
 * 判定：
 *   a1 != buf+off                → FAIL(gpr) step/idx 记录线程与轮次
 *   落点 [off, off+64) 非 0      → FAIL(data)
 *   ra 被污染                    → 由函数正常返回隐式校验（跳飞即 SIGNAL/TIMEOUT）
 */
#include "probe_c.h"
#include "probe_thread.h"

#define NT 2
#define ITERS 4096
#define STACK_QWORDS 1024
#define CHECK_EVERY 64

static u64 g_buf[NT][16] PROBE_ALIGN32; /* 128B per thread */
static u64 g_stack[NT][STACK_QWORDS] PROBE_ALIGN32;
static volatile u32 g_done[NT];
static volatile u32 g_spawn_err;
static volatile u32 g_a1_err[NT];
static volatile u32 g_data_err[NT];
/* 诊断：独立数组存同一计数器，区分"值真被污染"与"st.w 写错地址" */
static volatile u32 g_raw_a4[NT];
static volatile u32 g_raw_a6[NT];
/* 诊断：trap 前/后 $a4(k 上限) 快照 + s0 自检。
 * asm 内用符号立即数 li.d $s0, g_diag+N（汇编器直接生成，
 * 避开 GCC 把 "r"(&g_diag[id]) 输入错分到 $a0——实测快照写进 buf）。 */
/* 非 static：asm 内 la.local 字面引用需全局符号（static 会被当 extern 链接失败） */
u64 g_diag[NT][3] PROBE_ALIGN32;

#define WORKER(id, DIAGEXPR)                                                   \
/* ==== BEGIN fn=worker ==== */                                               \
static void worker##id(void *arg)                                             \
{                                                                             \
    u64 *buf = g_buf[id];                                                     \
    u32 a1_err = 0, data_err = 0;                                             \
                                                                              \
    for (unsigned k = 0; k < 16; k++)                                         \
        buf[k] = 0xAAAAAAAAAAAAAAAAull;                                       \
                                                                              \
    for (unsigned i = 0; i < ITERS; i++) {                                    \
        u64 off = (i & 1) ? 0x17 : 6;                                         \
        u64 expect = (u64)(unsigned long)buf + off;                           \
        u64 a1_out;                                                           \
        register u64 ra0 __asm__("$a0") = (u64)(unsigned long)buf;           \
        register u64 ra1 __asm__("$a1");                                     \
        register u64 rs2 __asm__("$s2") = off;                               \
                                                                              \
        /* 每轮三连前重填 0xAA：当轮校验不依赖跨轮状态 */                     \
        for (unsigned k = 0; k < 16; k++)                                     \
            buf[k] = 0xAAAAAAAAAAAAAAAAull;                                   \
                                                                              \
        __asm__ volatile("la.local $s0, " DIAGEXPR "\n\t"                     \
                         "st.d   $s2, $s0, 0\n\t"   /* trap 前 s2（应=off） */ \
                         "add.d  $a1, $a0, $s2\n\t"                           \
                         "xvldi  $xr0, 0\n\t"                                 \
                         "xvstx  $xr0, $a0, $s2\n\t"                          \
                         "xvst   $xr0, $a1, 32\n\t"                           \
                         "move   %0, $a1\n\t"                                 \
                         "st.d   $s2, $s0, 8\n\t"   /* trap 后 s2 */           \
                         "st.d   $a1, $s0, 16\n\t"  /* 三连后 a1 */           \
                         : "=r"(a1_out), "+r"(ra1)                            \
                         : "r"(ra0), "r"(rs2)                                 \
                         : "$s0", "$xr0", "memory");                         \
                                                                              \
        if (a1_out != expect)                                                 \
            a1_err++;                                                         \
                                                                              \
        /* 当轮立即比对 trap 后 s2（asm 快照已写 g_diag）：污染轮即报不等 CHECK */ \
        if (g_diag[id][1] != off)                                             \
            probe_fail('D', 3, id, off, g_diag[id][1]);                       \
                                                                              \
        /* 每轮监控 buf[0] 低 16 位：预填 0xaaaa，任何变 0 的轮当轮报出 */     \
        if ((buf[0] & 0xffff) != 0xaaaa)                                      \
            probe_fail('D', 4, i, buf[0], g_diag[id][1]);                     \
                                                                              \
        /* 每轮字节级校验当轮落点：[off,off+64) 必 0，外必 0xAA */           \
        for (unsigned k = 0; k < 16; k++) {                                   \
            u64 word = buf[k];                                                \
            for (unsigned b = 0; b < 8; b++) {                                \
                u64 addr = (u64)k * 8 + b;                                    \
                u8 want = (addr >= off && addr < off + 64) ? 0 : 0xaa;        \
                u8 got = (u8)(word >> (b * 8));                               \
                if (got != want)                                              \
                    probe_fail('D', 2, k * 8 + b, want, got);                 \
            }                                                                 \
        }                                                                     \
    }                                                                         \
                                                                              \
    g_a1_err[id] = a1_err;                                                    \
    g_data_err[id] = data_err;                                                \
    g_raw_a4[id] = data_err;                                                  \
    g_raw_a6[id] = a1_err;                                                    \
    __sync_synchronize();                                                     \
    g_done[id] = 1;                                                           \
    probe_thread_exit();                                                      \
}
/* ==== END fn=worker ==== */

WORKER(0, "g_diag+0")
WORKER(1, "g_diag+24")

#define SPAWN(id)                                                              \
    do {                                                                       \
        long _r = probe_clone(worker##id, &g_stack[id][STACK_QWORDS],          \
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
        if (g_a1_err[id])
            probe_fail('G', 1, id, g_raw_a6[id], g_a1_err[id]);
        if (g_data_err[id])
            /* pre=trap前 a4（应 16），post=trap 后 a4（应 16）。
             * 两者皆 16 但 g_data_err=0x400000 → 快照写丢/别处问题；
             * trap后≠16 → 三连 trap 改写 k 上限实锤；
             * g_diag[id][2]=s0 自检（应=diag 地址）。 */
            probe_fail('D', 2, id, (u32)g_diag[id][0], (u32)g_diag[id][1]);
    }
    return 0;
}
/* ==== END fn=probe ==== */
