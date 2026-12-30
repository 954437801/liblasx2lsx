/* SPDX-License-Identifier: MIT
 *
 * vec/tp_signal.c — JIT 期间异步信号必须看到正确的 $tp（musl/glibc TLS 指针）
 *
 * 旧实现把 thread_data_t* 放在 $tp（$scr3 保存用户 $tp）：JIT 代码执行期间
 * 收到异步信号时，信号处理器看到 $tp=thread_data 而非真实 TCB，musl 的
 * errno/栈保护等 TLS 访问全部错位。现实现改用 psABI 保留寄存器 $r21 作为
 * LA_TD（thread_data 基址），$tp 全程不动。
 *
 * 校验方式：
 *   1. 主线程把 $tp 设为一个已知的 fake TCB 地址；
 *   2. 另一 raw 线程每 1ms 通过 tgkill 给主线程发 SIGUSR1；
 *   3. 主线程执行长耗时 LASX 向量循环（触发 xvmap loop JIT，绝大多数时间
 *      处于 JIT 代码内）；
 *   4. 信号 handler 读取 $tp 与 $r21：
 *        - $tp 必须等于 fake TCB（不等即 FAIL GPR）；
 *        - 若 $r21 是高地址（= JIT td 基址，tctx 位于 mmap 区 ~0x7fxxxxxx00，
 *          静态主程序约 0x1200xxxx），说明信号确实落在 JIT 内，
 *          计入 jit_hits；要求 jit_hits > 0 以保证覆盖到目标窗口。
 */
#include "probe_c.h"
#include "probe_signal.h"
#include "probe_thread.h"

#define NR_NANOSLEEP 101
#define NR_TGKILL 131
#define NR_GETPID 172
#define NR_GETTID 178
#define SIGUSR1_N 10

__asm__(
    "    .text\n"
    "    .globl tp_hot_loop\n"
    "    .type  tp_hot_loop,@function\n"
    "tp_hot_loop:\n"
    "    xvld $xr0, $a0, 0\n"
    "    xvld $xr1, $a1, 0\n"
    "1:\n"
    "    xvfmadd.s $xr0, $xr0, $xr1, $xr0\n"
    "    xvfmadd.s $xr0, $xr0, $xr1, $xr0\n"
    "    xvfmadd.s $xr0, $xr0, $xr1, $xr0\n"
    "    xvfmadd.s $xr0, $xr0, $xr1, $xr0\n"
    "    addi.d $a2, $a2, -1\n"
    "    bnez   $a2, 1b\n"
    "    xvst $xr0, $a3, 0\n"
    "    jr $ra\n"
    "    .size tp_hot_loop, .-tp_hot_loop\n"
);
extern void tp_hot_loop(const void *a, const void *b, u64 n, void *c);

static u64 g_src[8] PROBE_ALIGN32;
static u64 g_other[8] PROBE_ALIGN32;
static u64 g_dst[8] PROBE_ALIGN32;
static u64 g_fake_tcb[128] PROBE_ALIGN32;
static u64 g_stack[1024] PROBE_ALIGN32;

static volatile u32 g_tid, g_tgid, g_stop, g_hits, g_jit_hits, g_mismatch;
static volatile u64 g_seen_tp, g_seen_r21;

static PROBE_NOINLINE u64 rd_tp(void)
{
    u64 v;
    __asm__ volatile("move %0, $tp" : "=r"(v));
    return v;
}

static PROBE_NOINLINE void wr_tp(u64 v)
{
    __asm__ volatile("move $tp, %0" : : "r"(v) : "memory");
}

static PROBE_NOINLINE u64 rd_r21(void)
{
    u64 v;
    __asm__ volatile("move %0, $r21" : "=r"(v));
    return v;
}

static PROBE_NOINLINE long raw3(long nr, long a0, long a1, long a2)
{
    register long r0 asm("$a0") = a0;
    register long r1 asm("$a1") = a1;
    register long r2 asm("$a2") = a2;
    register long r7 asm("$a7") = nr;
    __asm__ volatile("syscall 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7)
                     : "memory", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5",
                       "$t6", "$t7", "$t8");
    return r0;
}

static struct { long sec, nsec; } g_sleep = { 0, 1000000 };

static void sender(void *arg)
{
    (void)arg;
    while (!g_stop) {
        raw3(NR_TGKILL, g_tgid, g_tid, SIGUSR1_N);
        raw3(NR_NANOSLEEP, (long)&g_sleep, 0, 0);
    }
    probe_thread_exit();
}

/* ==== BEGIN fn=usr1_handler ==== */
static void usr1_handler(int sig, void *info, void *uctx)
{
    (void)sig;
    (void)info;
    (void)uctx;
    u64 tp = rd_tp();
    u64 r21 = rd_r21();
    g_seen_tp = tp;
    g_seen_r21 = r21;
    if (tp != (u64)(unsigned long)g_fake_tcb)
        g_mismatch = 1;
    /* mmap 区 tctx/thread_data 高地址（~0x7fxxxxxx00），静态 .text 在 ~0x1200xxxx */
    if (r21 >= 0x1000000000ull)
        g_jit_hits++;
    g_hits++;
}
/* ==== END fn=usr1_handler ==== */

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    unsigned i;
    struct k_sa old;

    g_tid = (u32)raw3(NR_GETTID, 0, 0, 0);
    g_tgid = (u32)raw3(NR_GETPID, 0, 0, 0);
    for (i = 0; i < 8; i++) {
        g_src[i] = 0x3f8000003f800000ull;
        g_other[i] = 0x3f0000003f000000ull;
        g_dst[i] = 0;
    }

    probe_install_sig(SIGUSR1_N, usr1_handler, 0, &old);

    long th = probe_clone(sender, &g_stack[1024], 0);
    if (th < 0)
        probe_fail('D', 1, 0, 0, (u64)th);

    u64 orig_tp = rd_tp();
    wr_tp((u64)(unsigned long)g_fake_tcb);

    /* 长期 LASX 循环：首次 trap 生成 xvmap loop JIT，此后主体在 JIT 内执行 */
    tp_hot_loop(g_src, g_other, 4000000ull, g_dst);
    tp_hot_loop(g_src, g_other, 4000000ull, g_dst);

    wr_tp(orig_tp);
    g_stop = 1;

    if (g_hits < 8)
        probe_fail('D', 2, 0, 8, g_hits);
    if (g_mismatch)
        probe_fail('G', 3, 0, (u64)(unsigned long)g_fake_tcb, g_seen_tp);
    if (g_jit_hits == 0)
        probe_fail('D', 4, 0, 1, g_jit_hits);

    probe_restore_sig(SIGUSR1_N, &old);
    return 0;
}
/* ==== END fn=probe ==== */
