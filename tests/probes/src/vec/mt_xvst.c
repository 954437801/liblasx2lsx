/* SPDX-License-Identifier: MIT
 *
 * vec/mt_xvst.c — 多线程 xvst 并发探针（4 线程）
 *
 * 阶段 1：每个线程反复 xvst 到**自己的** buffer（独立基址），验证不串写、不写坏；
 * 阶段 2：所有线程同时 xvst 到**同一个** buffer（同基址），验证 32B 整块不撕裂
 *         （最终内容必须完整属于某一个线程的 pattern）。
 *
 * 每个线程首次执行 LASX 都会各自分配 per-thread tctx，用来覆盖多线程上下文。
 */
#include "probe_c.h"
#include "probe_thread.h"

#define NT 4
#define ITERS 128
#define STACK_QWORDS 1024

union vec { u64 d[4]; u8 b[32]; };

static union vec g_own[NT] PROBE_ALIGN32;
static union vec g_seed[NT] PROBE_ALIGN32;
static union vec g_shared PROBE_ALIGN32;
static u64 g_stack[NT][STACK_QWORDS] PROBE_ALIGN32;
static volatile u32 g_done[NT];
static volatile u32 g_spawn_err;

static void worker(void *arg)
{
    unsigned id = (unsigned)(u64)arg;
    u64 pat = 0x0101010101010101ull * (u64)(id + 1);

    for (unsigned i = 0; i < 4; i++)
        g_seed[id].d[i] = pat;

    /* 阶段 1：独立基址 */
    for (unsigned i = 0; i < ITERS; i++) {
        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed[id].b), "r"(g_own[id].b) : "memory");
    }

    /* 阶段 2：同基址 */
    for (unsigned i = 0; i < ITERS; i++) {
        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed[id].b), "r"(g_shared.b) : "memory");
    }

    __sync_synchronize();
    g_done[id] = 1;
    probe_thread_exit();
}

#define SPAWN(id)                                                              \
    do {                                                                       \
        long _r = probe_clone(worker, &g_stack[id][STACK_QWORDS],              \
                              (void *)(u64)(id));                              \
        if (_r < 0) g_spawn_err |= 1u;                                         \
    } while (0)

int probe(void)
{
    for (unsigned i = 0; i < 4; i++)
        g_shared.d[i] = 0xAAAAAAAAAAAAAAAAull;

    SPAWN(0);
    SPAWN(1);
    SPAWN(2);
    SPAWN(3);

    while (g_done[0] + g_done[1] + g_done[2] + g_done[3] < NT)
        probe_sched_yield();
    __sync_synchronize();

    if (g_spawn_err)
        probe_fail('D', 0, 0xffff, 0, g_spawn_err);

    /* 阶段 1：每个线程自己的 buffer 必须是自己的 pattern */
    for (unsigned id = 0; id < NT; id++) {
        u64 pat = 0x0101010101010101ull * (u64)(id + 1);
        for (unsigned k = 0; k < 4; k++)
            CHECK_D(1, id * 32 + k * 8, pat, g_own[id].d[k]);
    }

    /* 阶段 2：共享 buffer 的 4 个 qword 必须同属一个线程的 pattern（不撕裂） */
    unsigned match = 0;
    for (unsigned id = 0; id < NT; id++) {
        u64 pat = 0x0101010101010101ull * (u64)(id + 1);
        unsigned ok = 1;
        for (unsigned k = 0; k < 4; k++)
            if (g_shared.d[k] != pat) ok = 0;
        if (ok) match++;
    }
    CHECK_D(2, 0, 1, match >= 1);

    return 0;
}
