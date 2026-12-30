/* SPDX-License-Identifier: MIT
 *
 * probe_signal.h — 无 libc 的信号/SCR 原语（rt_sigaction、restorer、LBT SCR 只读）
 *
 * 协议要点：
 *   - struct k_sa 与内核 asm-generic sigaction 布局一致（handler/flags/restorer/mask 各 8B）；
 *   - SA_RESTORER 必须置位并提供 probe_sig_restorer（rt_sigreturn=139），不依赖 vdso；
 *   - SCR0..SCR3 只读（movscr2gr raw word）：SCR0/1/2/3 被 rt/kmod 占用，禁止写；
 *   - 信号 handler 返回前须把 ucontext 的 sc_pc（uctx+40）+4 跳过 fault 指令，
 *     否则返回后重执行写指令造成无限信号。
 */
#ifndef PROBE_SIGNAL_H
#define PROBE_SIGNAL_H

#include "probe_c.h"

#define PROBE_NR_RT_SIGACTION 134
#define PROBE_NR_RT_SIGRETURN 139

#define PROBE_SA_RESTORER 0x04000000UL
#define PROBE_SA_SIGINFO  0x00000004UL
#define PROBE_SA_NODEFER  0x40000000UL

/* 内核 sigcontext::sc_pc 相对 handler 收到的 ucontext 起点的偏移：
 * 实测值 176（非头文件推算的 40）：kmod rt-fault 诊断与 rt-fault-uc q22 双重
 * 验证（sc_regs[32] @184）。新旧世界内核一致。 */
#define PROBE_UCONTEXT_PC 176

struct k_sa {
    u64 handler;
    u64 flags;
    u64 restorer;
    u64 mask;
};

/* ==== BEGIN fn=sig_restorer_stub ==== */
__asm__(
    "    .text\n"
    "    .globl probe_sig_restorer\n"
    "    .type  probe_sig_restorer,@function\n"
    "probe_sig_restorer:\n"
    "    li.w   $a7, 139\n"      /* __NR_rt_sigreturn */
    "    syscall 0\n"
    "    .size  probe_sig_restorer, .-probe_sig_restorer\n"
);
/* ==== END fn=sig_restorer_stub ==== */

extern void probe_sig_restorer(void);

/* ==== BEGIN fn=probe_sys_sigaction ==== */
static PROBE_NOINLINE long probe_sys_sigaction(int sig, const struct k_sa *act,
                                               struct k_sa *old)
{
    register long a0 asm("$a0") = sig;
    register long a1 asm("$a1") = (long)act;
    register long a2 asm("$a2") = (long)old;
    register long a3 asm("$a3") = 8;      /* sigsetsize */
    register long a7 asm("$a7") = PROBE_NR_RT_SIGACTION;
    __asm__ volatile("syscall 0"
                     : "+r"(a0)
                     : "r"(a1), "r"(a2), "r"(a3), "r"(a7)
                     : "memory", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5",
                       "$t6", "$t7", "$t8");
    return a0;
}
/* ==== END fn=probe_sys_sigaction ==== */

/* ==== BEGIN fn=probe_install_sig ==== */
/* 装 handler（SA_RESTORER|SA_SIGINFO|SA_NODEFER|extra），旧 act 存入 old */
static PROBE_NOINLINE void probe_install_sig(int sig, void (*handler)(int, void *, void *),
                                             u64 extra, struct k_sa *old)
{
    struct k_sa act;
    act.handler = (u64)handler;
    act.flags = PROBE_SA_RESTORER | PROBE_SA_SIGINFO | PROBE_SA_NODEFER | extra;
    act.restorer = (u64)probe_sig_restorer;
    act.mask = 0;
    probe_sys_sigaction(sig, &act, old);
}
/* ==== END fn=probe_install_sig ==== */

/* ==== BEGIN fn=probe_restore_sig ==== */
static PROBE_NOINLINE void probe_restore_sig(int sig, const struct k_sa *old)
{
    probe_sys_sigaction(sig, old, 0);
}
/* ==== END fn=probe_restore_sig ==== */

/* ucontext sc_pc +4：跳过 4 字节的 fault 指令（LoongArch 定长 32 位） */
#define PROBE_UCONTEXT_SKIP4(uctx) \
    (*(u64 *)((char *)(uctx) + PROBE_UCONTEXT_PC) += 4)

/* LBT SCR 只读（raw word：movscr2gr $a0, $scrN = 0x00000c00|(N<<5)|4）。
 * 仅在 CPU 支持 LBT 时可执行，否则 SIGILL——调用方需装 SIGILL handler 兜底。 */
static PROBE_NOINLINE u64 probe_rd_scr(int n)
{
    u64 v;
    switch (n) {
    case 0: __asm__ volatile(".word 0x00000c04" : "=r"(v)); break;
    case 1: __asm__ volatile(".word 0x00000c24" : "=r"(v)); break;
    case 2: __asm__ volatile(".word 0x00000c44" : "=r"(v)); break;
    default: __asm__ volatile(".word 0x00000c64" : "=r"(v)); break;
    }
    return v;
}

/* FCSR0 读写（raw word：movfcsr2gr/movgr2fcsr，见 lasx_kproto.h） */
static PROBE_NOINLINE u64 probe_rd_fcsr(void)
{
    register u64 r asm("$a0");
    __asm__ volatile(".word 0x0114c804" : "=r"(r));   /* movfcsr2gr $a0, $fcsr0 */
    return r;
}

static PROBE_NOINLINE void probe_wr_fcsr(u64 v)
{
    register u64 r asm("$a0") = v;
    __asm__ volatile(".word 0x0114c080" : : "r"(r) : "memory"); /* movgr2fcsr $fcsr0, $a0 */
}

/* FCC 读写（movcf2gr/movgr2cf 助记符，entry.S 同款可用） */
static PROBE_NOINLINE u64 probe_rd_fcc0(void)
{
    u64 v;
    __asm__ volatile("movcf2gr %0, $fcc0" : "=r"(v));
    return v;
}

static PROBE_NOINLINE void probe_wr_fcc0(u64 v)
{
    __asm__ volatile("movgr2cf $fcc0, %0" : : "r"(v) : "memory");
}

#endif /* PROBE_SIGNAL_H */
