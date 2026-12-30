/* SPDX-License-Identifier: MIT
 *
 * liblasx2lsx — LASX instruction emulation library for LoongArch
 * Copyright (c) 2026 liblasx2lsx contributors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 */

#include "lasx_mem.h"
#include "debug.h"
#include "lasx_emu_private.h"
#include "thread_data.h"
#include "lasx_interpret.h"

void do_lasx_emu_xvld(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvld %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0xfff;
    off = (off << 20) >> 20;
    unsigned long long mem = UC_GPR(uc, rj);
    long long* p = (void*)(mem + off);

    vreg_write_64(uc, td, xd, 0, p[0]);
    vreg_write_64(uc, td, xd, 1, p[1]);
    vreg_write_64(uc, td, xd, 2, p[2]);
    vreg_write_64(uc, td, xd, 3, p[3]);

}

/* ==== BEGIN fn=xvst_dbg_report ==== */
/* Debug: when an xvst target lands in the low (unmapped) range, report the
 * emulation inputs to the kernel log via an INE hypercall so we can tell
 * whether the ucontext was mis-filled or the base register read went wrong.
 * $a4 carries a second read of the same slot taken just before the hypercall:
 * equal to $a3 -> the value changed between the emulation read and here;
 * equal to the kernel-side read -> the two sides address different storage. */
#define XVST_DBG_MAGIC 0x4c41535858565354ULL /* "LASXXVST" */
static void xvst_dbg_report(ucontext_t* uc, unsigned int instr, int rj,
                            unsigned long long mem)
{
    unsigned long long recheck = UC_GPR(uc, rj);
    register unsigned long r_a0 __asm__("$a0") = (unsigned long)(uintptr_t)uc;
    register unsigned long r_a1 __asm__("$a1") = (unsigned long)instr;
    register unsigned long r_a2 __asm__("$a2") = (unsigned long)rj;
    register unsigned long r_a3 __asm__("$a3") = (unsigned long)mem;
    register unsigned long r_a4 __asm__("$a4") = (unsigned long)recheck;
    register unsigned long r_a7 __asm__("$a7") = XVST_DBG_MAGIC;
    __asm__ volatile(".word 0x00000000\n\tibar 0"
                     : "+r"(r_a0), "+r"(r_a1), "+r"(r_a2), "+r"(r_a3), "+r"(r_a4)
                     : "r"(r_a7) : "memory");
}
/* ==== END fn=xvst_dbg_report ==== */

void do_lasx_emu_xvst(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvst %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0xfff;
    off = (off << 20) >> 20;
    unsigned long long mem = UC_GPR(uc, rj);
    long long* p = (void*)(mem + off);

#ifdef LASX_XVST_DBG
    if ((mem + (long long)off) < 0x10000UL ||
        mem < 0x120000000UL || mem >= 0x130000000UL)
        xvst_dbg_report(uc, instr, rj, mem);
#endif

    p[0] = vreg_read_64(uc, td, xd, 0);
    p[1] = vreg_read_64(uc, td, xd, 1);
    p[2] = vreg_read_64(uc, td, xd, 2);
    p[3] = vreg_read_64(uc, td, xd, 3);

}

void do_lasx_emu_xvldrepl_b(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvldrepl.b %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0xffc;
    off = (off << 20) >> 20;
    unsigned long long mem = UC_GPR(uc, rj) + off;
    uint8_t val = *(uint8_t*)mem;

    for (int i = 0; i < 32; i++) {
        vreg_write_8(uc, td, xd, i, val);
    }

}

void do_lasx_emu_xvldrepl_h(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvldrepl.h %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0x7ff;
    off = (off << 21) >> 21;
    unsigned long long mem = UC_GPR(uc, rj) + (off << 1);
    uint16_t val = *(uint16_t*)mem;

    for (int i = 0; i < 16; i++) {
        vreg_write_16(uc, td, xd, i, val);
    }

}

void do_lasx_emu_xvldrepl_w(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvldrepl.w %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0x3ff;
    off = (off << 22) >> 22;
    unsigned long long mem = UC_GPR(uc, rj) + (off << 2);
    uint32_t val = *(uint32_t*)mem;

    for (int i = 0; i < 8; i++) {
        vreg_write_32(uc, td, xd, i, val);
    }

}

void do_lasx_emu_xvldrepl_d(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvldrepl.d %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int off = (instr >> 10) & 0x1ff;
    off = (off << 23) >> 23;
    unsigned long long mem = UC_GPR(uc, rj) + (off << 3);
    uint64_t val = *(uint64_t*)mem;

    vreg_write_64(uc, td, xd, 0, val);
    vreg_write_64(uc, td, xd, 1, val);
    vreg_write_64(uc, td, xd, 2, val);
    vreg_write_64(uc, td, xd, 3, val);

}

void do_lasx_emu_xvstelm_b(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvstelm.b %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int si8 = (int8_t)(instr >> 10);
    int idx = (instr >> 18) & 0x1f;
    unsigned long long mem = UC_GPR(uc, rj) + si8;
    uint8_t* p = (void*)(mem);
    uint64_t val = vreg_read_64(uc, td, xd, idx / 8);
    int shift = (idx % 8) * 8;
    *p = (uint8_t)(val >> shift);
}

void do_lasx_emu_xvstelm_h(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvstelm.h %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int si8 = (int8_t)(instr >> 10);
    int idx = (instr >> 18) & 0xf;
    unsigned long long mem = UC_GPR(uc, rj) + (si8 << 1);
    uint16_t* p = (void*)(mem);
    uint64_t val = vreg_read_64(uc, td, xd, idx / 4);
    int shift = (idx % 4) * 16;
    *p = (uint16_t)(val >> shift);
}

void do_lasx_emu_xvstelm_w(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvstelm.w %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int si8 = (int8_t)(instr >> 10);
    int idx = (instr >> 18) & 0x7;
    unsigned long long mem = UC_GPR(uc, rj) + (si8 << 2);
    uint32_t* p = (void*)(mem);
    uint64_t val = vreg_read_64(uc, td, xd, idx / 2);
    int shift = (idx % 2) * 32;
    *p = (uint32_t)(val >> shift);
}

void do_lasx_emu_xvstelm_d(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvstelm.d %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    int si8 = (int8_t)(instr >> 10);
    int idx = (instr >> 18) & 0x3;
    unsigned long long mem = UC_GPR(uc, rj) + (si8 << 3);
    uint64_t* p = (void*)(mem);
    *p = vreg_read_64(uc, td, xd, idx);
}

void do_lasx_emu_xvldx(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvldx %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int rk = (instr >> 10) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    unsigned long long mem = UC_GPR(uc, rj) + UC_GPR(uc, rk);
    uint64_t* p = (void*)mem;

    vreg_write_64(uc, td, xd, 0, p[0]);
    vreg_write_64(uc, td, xd, 1, p[1]);
    vreg_write_64(uc, td, xd, 2, p[2]);
    vreg_write_64(uc, td, xd, 3, p[3]);

}

void do_lasx_emu_xvstx(ucontext_t* uc, unsigned int instr)
{
    thread_data_t* td = thread_data_get();
    tdlog("%16lx : emulate xvstx %08x\n", (unsigned long)UC_PC(uc), instr);

    int rj = (instr >> 5) & 0x1f;
    int rk = (instr >> 10) & 0x1f;
    int xd = (instr >> 0) & 0x1f;
    unsigned long long base = UC_GPR(uc, rj);
    unsigned long long mem = base + UC_GPR(uc, rk);
    uint64_t* p = (void*)mem;

    /* Debug: mt_trio 探针 off 只会是 6/0x17；仿真侧 UC_GPR(rk) 若读到
     * 错值（ucontext s2 槽被污染，用户态 s2 却正常），mem-base 必不在此
     * 集合 —— 立即上报 uc 读值供与用户态现场对比。
     * 默认不编译（-DLASX_XVST_DBG 开启），避免生产热路径每条
     * xvldrepl_b 都触发 INE hypercall + pr_err。 */
#ifdef LASX_XVST_DBG
    {
        unsigned long long rk_val = mem - base;
        if (rk_val != 6 && rk_val != 0x17)
            xvst_dbg_report(uc, instr, rj, mem);
    }
#endif

    p[0] = vreg_read_64(uc, td, xd, 0);
    p[1] = vreg_read_64(uc, td, xd, 1);
    p[2] = vreg_read_64(uc, td, xd, 2);
    p[3] = vreg_read_64(uc, td, xd, 3);

}
