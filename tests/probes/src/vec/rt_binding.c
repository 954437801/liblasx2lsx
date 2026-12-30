/* SPDX-License-Identifier: MIT
 *
 * vec/rt_binding.c — rt 绑定路径重放（复现清单第 4 条）
 *
 * 现场 rt-fault 崩在 rt 内 `stx.d`（基址被打成 0x20）。本探针在 rt 接管下
 * 反复走「trap 进 rt → 绑定/恢复 → 返回」，钉死关键状态的往返不变量：
 *
 *   step 1：SCR1/SCR2/SCR3 只读不变量（trap 前后必须一致，SCR2 须已绑定非 0）
 *           —— CPU 无 LBT（如 QEMU）时 SIGILL 兜底跳过本阶段
 *   step 2：stx.d 基址复刻（$s3/$a5/$a0 持有基址/索引/值，穿插 xvst trap，
 *           trap 前后寄存器与落点都必须保持正确）
 *   step 3：FCSR0/FCC0 往返（rt 保存/恢复 FCSR、FCC 正确性）
 *   step 4：高密度 trap（256 轮 xvst 递增落点）
 */
#include "probe_c.h"
#include "probe_signal.h"

#define NROUNDS 64
#define HIROUNDS 256
#define REG_MARK 0x5A5A5A5A5A5A5A5Aull

static volatile u32 g_sigill;
static struct k_sa g_old_sigill;

/* ==== BEGIN fn=ill_handler ==== */
/* LBT/FCSR 指令不被支持时跳过该指令（pc+4），标记后跳过对应阶段 */
static void ill_handler(int sig, void *info, void *uctx)
{
    (void)sig;
    (void)info;
    PROBE_UCONTEXT_SKIP4(uctx);
    g_sigill = 1;
}
/* ==== END fn=ill_handler ==== */

union vec128 { u64 d[16]; u8 b[128]; };

static union vec128 g_buf PROBE_ALIGN32;
static u64 g_seed[4] PROBE_ALIGN32;
static u64 g_fcc_before, g_fcsr_before;

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    unsigned i, r;

    for (i = 0; i < 4; i++)
        g_seed[i] = 0x1122334455667788ull * (i + 1);
    for (i = 0; i < 16; i++)
        g_buf.d[i] = 0;

    probe_install_sig(4 /* SIGILL */, ill_handler, 0, &g_old_sigill);

    /* 预热：首次 xvst 触发 rt 接管并完成 SCR 绑定（SCR2 是 trap 时才写的） */
    __asm__ volatile("xvld $xr0, %0, 0\n\t"
                     "xvst $xr0, %1, 0\n\t"
                     :: "r"(g_seed), "r"(g_buf.b) : "memory");

    /* ---- step 1：SCR 只读不变量 ---- */
    u64 scr1_b = 0, scr2_b = 0, scr3_b = 0;
    if (!g_sigill) {
        scr1_b = probe_rd_scr(1);
        scr2_b = probe_rd_scr(2);
        scr3_b = probe_rd_scr(3);
        if (g_sigill)
            goto scr_done;
        /* SCR2 必须已由 rt/kmod 绑定为非 0（thread_data 指针） */
        if (scr2_b == 0)
            probe_fail('D', 1, 2, 1, 0);
        for (i = 0; i < 16; i++) {
            __asm__ volatile("xvld $xr0, %0, 0\n\t"
                             "xvst $xr0, %1, 0\n\t"
                             :: "r"(g_seed), "r"(g_buf.b) : "memory");
        }
        u64 scr1_a = probe_rd_scr(1);
        u64 scr2_a = probe_rd_scr(2);
        u64 scr3_a = probe_rd_scr(3);
        if (g_sigill)
            goto scr_done;
        if (scr1_a != scr1_b)
            probe_fail('D', 1, 1, scr1_b, scr1_a);
        if (scr2_a != scr2_b)
            probe_fail('D', 1, 2, scr2_b, scr2_a);
        if (scr3_a != scr3_b)
            probe_fail('D', 1, 3, scr3_b, scr3_a);
    }
scr_done:
    probe_mark('1');

    /* ---- step 2：stx.d 基址复刻（现场 rt-fault 形态） ---- */
    for (r = 0; r < NROUNDS; r++) {
        u64 idx = ((u64)(r & 3) + 1) * 8;   /* 8/16/24/32 字节索引轮转 */
        void *base = g_buf.b + 64;          /* 落点分区，避开 xvst 的 [0..31] */
        u64 s3_after = 0, a5_after = 0;

        __asm__ volatile(
            "move   $s3, %2\n\t"
            "move   $a5, %3\n\t"
            "ld.d   $a0, %4, 0\n\t"
            "stx.d  $a0, $s3, $a5\n\t"     /* base+idx */
            "xvld   $xr0, %4, 0\n\t"
            "xvst   $xr0, %5, 0\n\t"       /* trap → rt */
            "move   %0, $s3\n\t"
            "move   %1, $a5\n\t"
            : "=r"(s3_after), "=r"(a5_after)
            : "r"(base), "r"(idx), "r"(g_seed), "r"(g_buf.b)
            : "$s3", "$a5", "$a0", "$xr0", "memory");

        if (s3_after != (u64)base)
            probe_fail('D', 2, 1, (u64)base, s3_after);
        if (a5_after != idx)
            probe_fail('D', 2, 2, idx, a5_after);

        /* trap 后重写同落点（trap 不得破坏基址寄存器） */
        __asm__ volatile(
            "move   $s3, %0\n\t"
            "move   $a5, %1\n\t"
            "ld.d   $a0, %2, 0\n\t"
            "stx.d  $a0, $s3, $a5\n\t"
            "xvld   $xr0, %2, 0\n\t"
            "xvst   $xr0, %3, 0\n\t"
            :
            : "r"(base), "r"(idx), "r"(g_seed), "r"(g_buf.b + 32)
            : "$s3", "$a5", "$a0", "$xr0", "memory");

        /* stx.d 落点校验（base+idx）与两次 xvst 落点校验 */
        u64 got = *(u64 *)(g_buf.b + 64 + idx);
        if (got != g_seed[0])
            probe_fail('D', 2, 3 + (unsigned)idx, g_seed[0], got);
        for (i = 0; i < 4; i++) {
            u64 v = g_buf.d[i];
            if (v != g_seed[i])
                probe_fail('D', 2, 16 + i * 8, g_seed[i], v);
            v = g_buf.d[4 + i];
            if (v != g_seed[i])
                probe_fail('D', 2, 48 + i * 8, g_seed[i], v);
        }
    }

    /* ---- step 3：FCSR0/FCC0 往返 ---- */
    g_fcsr_before = probe_rd_fcsr();
    g_fcc_before = probe_rd_fcc0();
    for (i = 0; i < 8; i++) {
        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed), "r"(g_buf.b) : "memory");
    }
    u64 fcsr_a = probe_rd_fcsr();
    u64 fcc_a = probe_rd_fcc0();
    if (fcsr_a != g_fcsr_before)
        probe_fail('D', 3, 0, g_fcsr_before, fcsr_a);
    if (fcc_a != g_fcc_before)
        probe_fail('D', 3, 8, g_fcc_before, fcc_a);

    /* 改写 FCSR 舍入模式位（RM 9:8）与 FCC0，trap 后必须原样保留 */
    probe_wr_fcsr(g_fcsr_before ^ 0x300);
    probe_wr_fcc0(1);
    for (i = 0; i < 8; i++) {
        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed), "r"(g_buf.b) : "memory");
    }
    u64 fcsr_b = probe_rd_fcsr();
    u64 fcc_b = probe_rd_fcc0();
    if (fcsr_b != (g_fcsr_before ^ 0x300))
        probe_fail('D', 3, 16, g_fcsr_before ^ 0x300, fcsr_b);
    if (fcc_b != 1)
        probe_fail('D', 3, 24, 1, fcc_b);
    probe_wr_fcsr(g_fcsr_before);
    probe_wr_fcc0(g_fcc_before);

    /* ---- step 4：高密度 trap ---- */
    for (r = 0; r < HIROUNDS; r++) {
        unsigned off = (r & 3) * 4;
        __asm__ volatile("xvld $xr0, %0, 0\n\t"
                         "xvst $xr0, %1, 0\n\t"
                         :: "r"(g_seed), "r"(g_buf.b + off * 8) : "memory");
        for (i = 0; i < 4; i++) {
            u64 v = g_buf.d[off + i];
            if (v != g_seed[i])
                probe_fail('D', 4, (off + i) * 8, g_seed[i], v);
        }
    }

    probe_restore_sig(4, &g_old_sigill);
    return 0;
}
/* ==== END fn=probe ==== */
