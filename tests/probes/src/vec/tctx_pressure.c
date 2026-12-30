/* SPDX-License-Identifier: MIT
 *
 * vec/tctx_pressure.c — 地址空间 / 线程上下文复用压力
 *
 * 阶段 1：mmap→xvst→munmap 共 MAP_ROUNDS 轮，验证频繁分配/释放后向量写仍落在正确页；
 * 阶段 2：clone→xvst→exit 共 THR_ROUNDS 轮，每轮新线程首次执行 LASX（各自分配/复用
 *         per-thread tctx），验证复用后的基址记账与结果仍然正确。
 */
#include "probe_c.h"
#include "probe_thread.h"

#define MAP_ROUNDS 400
#define THR_ROUNDS 128
#define STACK_QWORDS 1024

union vec { u64 d[4]; u8 b[32]; };

static union vec g_seed PROBE_ALIGN32;
static union vec g_expect PROBE_ALIGN32;
static u64 g_stack[STACK_QWORDS] PROBE_ALIGN32;
static volatile u32 g_done;

static void *sys_mmap(u64 len)
{
    register long a0 asm("$a0") = 0;
    register long a1 asm("$a1") = (long)len;
    register long a2 asm("$a2") = 3;      /* PROT_READ|PROT_WRITE */
    register long a3 asm("$a3") = 0x22;   /* MAP_PRIVATE|MAP_ANONYMOUS */
    register long a4 asm("$a4") = -1;
    register long a5 asm("$a5") = 0;
    register long a7 asm("$a7") = 222;    /* __NR_mmap */
    /* 必须 clobber 全部 caller-saved 临时寄存器：现场内核的 syscall 会改写 t0-t8，
     * 不声明时 GCC 会把跨 syscall 使用的值错留在 t 寄存器上。 */
    __asm__ volatile("syscall 0"
                     : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5), "+r"(a7)
                     :
                     : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return (void *)a0;
}

static long sys_munmap(void *p, u64 len)
{
    register long a0 asm("$a0") = (long)p;
    register long a1 asm("$a1") = (long)len;
    register long a7 asm("$a7") = 215;    /* __NR_munmap */
    __asm__ volatile("syscall 0"
                     : "+r"(a0), "+r"(a1), "+r"(a7)
                     :
                     : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return a0;
}

static void thr_worker(void *arg)
{
    union vec *dst = (union vec *)arg;
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvst $xr0, %1, 0\n\t"
                     :: "r"(g_seed.b), "r"(dst->b) : "memory");
    __sync_synchronize();
    g_done = 1;
    probe_thread_exit();
}

int probe(void)
{
    for (unsigned i = 0; i < 4; i++)
        g_seed.d[i] = 0x5a5a5a5a5a5a5a5aull;

    /* 阶段 1：mmap / xvst / munmap 反复 */
    for (unsigned r = 0; r < MAP_ROUNDS; r++) {
        void *p = sys_mmap(4096);
        if ((long)p < 0 && (long)p > -4096)
            probe_fail('D', 1, r, 0, (u64)(long)p);

        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed.b), "r"(p) : "memory");

        u64 *q = (u64 *)p;
        for (unsigned k = 0; k < 4; k++)
            CHECK_D(1, r * 32 + k * 8, g_seed.d[k], q[k]);

        long mr = sys_munmap(p, 4096);
        if (mr < 0)
            probe_fail('D', 3, r, 0, (u64)mr);
    }

    /* 阶段 2：clone / xvst / exit 反复，每轮一个新线程 */
    for (unsigned r = 0; r < THR_ROUNDS; r++) {
        for (unsigned i = 0; i < 4; i++)
            g_expect.d[i] = 0xAAAAAAAAAAAAAAAAull;
        __sync_synchronize();
        g_done = 0;

        long tid = probe_clone(thr_worker, &g_stack[STACK_QWORDS], &g_expect);
        if (tid < 0 && tid > -4096)
            probe_fail('D', 2, r, 0, (u64)tid);

        while (!g_done)
            probe_sched_yield();
        __sync_synchronize();

        for (unsigned k = 0; k < 4; k++)
            CHECK_D(2, r * 32 + k * 8, g_seed.d[k], g_expect.d[k]);
    }

    return 0;
}
