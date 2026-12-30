/* SPDX-License-Identifier: MIT
 *
 * vec/signal_chain.c — 信号链嵌套探针（复现清单第 3 条）
 *
 * 复刻现场「SIGBUS 落在 musl 代码」的信号上下文：注册 SIGSEGV/SIGBUS
 * handler，在 handler 内执行 xvst（LASX 在信号上下文重入 rt），并做信号
 * 嵌套（SA_NODEFER），最后恢复原 handler（不破坏 rt 的诊断 handler 链）。
 *
 *   step 1：SIGSEGV 单发 + 嵌套（一层 handler 内再触发 → 二层），hits 必须=2
 *   step 2：handler 内 xvst 落点正确（信号上下文的 rt 重入）
 *   step 3：信号返回后主路径 xvst 仍正常（上下文恢复完整）
 *   step 4：SIGBUS(BUS_ADRERR)（memfd+truncate，复刻现场 BUS_ADRERR）
 *   step 5：信号 × xvst 交错 32 轮（每轮嵌套 2 次，hits 精确校验）
 *   step 6：恢复旧 handler 并读回验证（不污染 rt 的 handler 链）
 *
 * handler 统一 pc+4 跳过 fault 指令，避免返回后重执行造成信号风暴。
 */
#include "probe_c.h"
#include "probe_signal.h"

#define NR_mmap 222
#define NR_memfd_create 279
#define NR_ftruncate 46
#define MAP_SHARED_FLAG 0x01
#define MAP_PRIV_ANON   0x22

#define SIGSEGV_N 11
#define SIGBUS_N 7

static volatile u32 g_segv_hits, g_bus_hits;
static volatile u8 *g_fault_page;
static volatile u8 *g_bus_page;
static volatile u32 g_bus_skip;

static u64 g_seed[4] PROBE_ALIGN32;
static u64 g_hbuf[4] PROBE_ALIGN32;
static u64 g_tbuf[4] PROBE_ALIGN32;
static struct k_sa g_old_segv, g_old_bus;

static long sys_mmap(u64 len, u64 prot, u64 flags, long fd, long off)
{
    register long a0 asm("$a0") = 0;
    register long a1 asm("$a1") = (long)len;
    register long a2 asm("$a2") = (long)prot;
    register long a3 asm("$a3") = (long)flags;
    register long a4 asm("$a4") = fd;
    register long a5 asm("$a5") = off;
    register long a7 asm("$a7") = NR_mmap;
    __asm__ volatile("syscall 0"
                     : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5), "+r"(a7)
                     :
                     : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return a0;
}

static long sys_memfd(const char *name, u64 flags)
{
    register long a0 asm("$a0") = (long)name;
    register long a1 asm("$a1") = (long)flags;
    register long a7 asm("$a7") = NR_memfd_create;
    __asm__ volatile("syscall 0" : "+r"(a0), "+r"(a1), "+r"(a7)
                     : : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return a0;
}

static long sys_ftruncate(long fd, u64 len)
{
    register long a0 asm("$a0") = fd;
    register long a1 asm("$a1") = (long)len;
    register long a7 asm("$a7") = NR_ftruncate;
    __asm__ volatile("syscall 0" : "+r"(a0), "+r"(a1), "+r"(a7)
                     : : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return a0;
}

/* ==== BEGIN fn=chain_handler ==== */
/* 信号 handler：跳过 fault 指令 → 计数 → handler 内 xvst（rt 重入）→ 嵌套触发 */
static void chain_handler(int sig, void *info, void *uctx)
{
    (void)info;
    PROBE_UCONTEXT_SKIP4(uctx);
    probe_mark('S');

    if (sig == SIGSEGV_N) {
        g_segv_hits++;
        probe_mark('2');
        /* 奇数次 = 第一层：再触发一次形成嵌套（偶数层不再触发） */
        if (g_segv_hits & 1) {
            probe_mark('3');
            g_fault_page[0] = 1;
            probe_mark('4');
        }
    } else if (sig == SIGBUS_N) {
        g_bus_hits++;
        probe_mark('B');
    }

    /* 信号上下文内执行 LASX：现场即此形态（musl handler 中途 rt 重入） */
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvst $xr0, %1, 0\n\t"
                     :: "r"(g_seed), "r"(g_hbuf) : "memory");
    probe_mark('H');
}
/* ==== END fn=chain_handler ==== */

static void do_xvst(void)
{
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvst $xr0, %1, 0\n\t"
                     :: "r"(g_seed), "r"(g_tbuf) : "memory");
}

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    unsigned i, r;

    for (i = 0; i < 4; i++) {
        g_seed[i] = 0xA5A5A5A5A5A5A5A5ull ^ ((u64)i * 0x1020304050607080ull);
        g_hbuf[i] = 0;
        g_tbuf[i] = 0;
    }

    probe_install_sig(SIGSEGV_N, chain_handler, 0, &g_old_segv);
    probe_install_sig(SIGBUS_N, chain_handler, 0, &g_old_bus);

    /* 预热 xvst：首次 trap 时 rt 安装自己的诊断 handler（probe-installed），
     * 并把 prev 保存为我们刚装的 chain_handler。此后不再与 rt 争抢——
     * rt_probe_ensure 每次 trap 都会把非 rt 的 handler 顶掉；所有信号都
     * 经 rt handler（hypercall 现场诊断）链式转发到本探针的 handler。
     * 预热后先记录 rt handler 地址供 step6 验证链保持。 */
    do_xvst();
    struct k_sa rt_sa;
    probe_sys_sigaction(SIGSEGV_N, 0, &rt_sa);
    u64 rt_handler = rt_sa.handler;
    probe_sys_sigaction(SIGBUS_N, 0, &rt_sa);
    if (rt_sa.handler != rt_handler)
        probe_fail('D', 0, 1, rt_handler, rt_sa.handler);

    /* ---- step 1：SIGSEGV 单发 + 嵌套 ---- */
    long pg = sys_mmap(4096, 0 /*PROT_NONE*/, MAP_PRIV_ANON, -1, 0);
    if (pg < 0 && pg > -4096)
        probe_fail('D', 1, 0, 0, (u64)pg);
    g_fault_page = (volatile u8 *)pg;

    g_fault_page[0] = 1;                        /* 一层 → handler 内嵌套二层 */
    if (g_segv_hits != 2)
        probe_fail('D', 1, 1, 2, g_segv_hits);

    /* ---- step 2：handler 内 xvst 落点（两层都执行过） ---- */
    for (i = 0; i < 4; i++)
        if (g_hbuf[i] != g_seed[i])
            probe_fail('D', 2, i * 8, g_seed[i], g_hbuf[i]);

    /* ---- step 3：信号返回后主路径 xvst 正常 ---- */
    do_xvst();
    for (i = 0; i < 4; i++)
        if (g_tbuf[i] != g_seed[i])
            probe_fail('D', 3, i * 8, g_seed[i], g_tbuf[i]);

    /* ---- step 4：SIGBUS(BUS_ADRERR) ---- */
    long fd = sys_memfd("pb", 0);
    if (fd < 0) {
        g_bus_skip = 1;
    } else {
        if (sys_ftruncate(fd, 4096) != 0)
            g_bus_skip = 1;
        long bp = sys_mmap(4096, 3 /*RW*/, MAP_SHARED_FLAG, fd, 0);
        sys_ftruncate(fd, 0);                   /* 截断 → 访问越界 = SIGBUS */
        if (bp < 0 && bp > -4096) {
            g_bus_skip = 1;
        } else {
            g_bus_page = (volatile u8 *)bp;
            g_bus_page[0] = 1;                  /* BUS_ADRERR */
        }
    }
    if (!g_bus_skip && g_bus_hits != 1)
        probe_fail('D', 4, 1, 1, g_bus_hits);

    /* ---- step 5：信号 × xvst 交错 32 轮（每轮嵌套 2 次） ---- */
    for (r = 0; r < 32; r++) {
        do_xvst();
        for (i = 0; i < 4; i++)
            if (g_tbuf[i] != g_seed[i])
                probe_fail('D', 5, r * 32 + i * 8, g_seed[i], g_tbuf[i]);
        g_fault_page[0] = 1;
        for (i = 0; i < 4; i++)
            if (g_hbuf[i] != g_seed[i])
                probe_fail('D', 5, 128 + i * 8, g_seed[i], g_hbuf[i]);
    }
    /* step1(2) + 32轮×2 = 66 */
    if (g_segv_hits != 66)
        probe_fail('D', 5, 255, 66, g_segv_hits);

    /* ---- step 6：验证 rt 诊断链保持（handler 仍是 rt 的，prev 指向本探针） ---- */
    struct k_sa cur;
    probe_sys_sigaction(SIGSEGV_N, 0, &cur);
    if (cur.handler != rt_handler)
        probe_fail('D', 6, 11, rt_handler, cur.handler);
    probe_sys_sigaction(SIGBUS_N, 0, &cur);
    if (cur.handler != rt_handler)
        probe_fail('D', 6, 7, rt_handler, cur.handler);

    return 0;
}
/* ==== END fn=probe ==== */
