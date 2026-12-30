/* SPDX-License-Identifier: MIT
 *
 * probe_thread.h — 无 libc 的最小线程/等待原语（LoongArch，asm-generic syscall 号）
 *
 * probe_clone(fn, stack_top, arg)：CLONE_VM|FS|FILES|SIGHAND|THREAD|SYSVSEM。
 *   子线程在内核切换后的新栈上直接调用 fn(arg)，返回后 exit(93)，不会回到父栈。
 *   父线程返回子线程 tid（>0）或负 errno。
 *
 * 注意：子线程不设 TLS（无 CLONE_SETTLS），线程内不得使用任何依赖 $tp 的代码。
 */
#ifndef PROBE_THREAD_H
#define PROBE_THREAD_H

#include "probe_c.h"

/* 0x50f00 = CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM */
__asm__(
    "    .text\n"
    "    .globl probe_clone\n"
    "    .type  probe_clone,@function\n"
    "probe_clone:\n"
    "    move   $t0, $a0\n"          /* fn */
    "    move   $t1, $a1\n"          /* stack_top */
    "    move   $t2, $a2\n"          /* arg */
    "    addi.d $t1, $t1, -16\n"
    "    st.d   $t0, $t1, 0\n"       /* 子栈上保存 fn/arg */
    "    st.d   $t2, $t1, 8\n"
    "    li.w   $a0, 0x50f00\n"      /* flags */
    "    move   $a1, $t1\n"          /* stack */
    "    move   $a2, $zero\n"
    "    move   $a3, $zero\n"
    "    move   $a4, $zero\n"
    "    li.w   $a7, 220\n"          /* __NR_clone */
    "    syscall 0\n"
    "    beqz   $a0, 1f\n"
    "    jr     $ra\n"               /* 父线程 */
    "1:\n"                           /* 子线程 */
    "    ld.d   $t0, $sp, 0\n"
    "    ld.d   $a0, $sp, 8\n"
    "    jirl   $ra, $t0, 0\n"       /* fn(arg) */
    "    li.w   $a7, 93\n"           /* __NR_exit */
    "    syscall 0\n"
    "    .size  probe_clone, .-probe_clone\n"
);

long probe_clone(void (*fn)(void *), void *stack_top, void *arg);

static PROBE_NOINLINE void probe_thread_exit(void)
{
    register long a0 asm("$a0") = 0;
    register long a7 asm("$a7") = 93;
    __asm__ volatile("syscall 0" : : "r"(a0), "r"(a7) : "memory");
    __builtin_unreachable();
}

static PROBE_NOINLINE void probe_sched_yield(void)
{
    register long a7 asm("$a7") = 124;
    __asm__ volatile("syscall 0" : : "r"(a7) : "memory");
}

#endif /* PROBE_THREAD_H */
