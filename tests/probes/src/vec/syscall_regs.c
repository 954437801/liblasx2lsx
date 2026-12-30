/* SPDX-License-Identifier: MIT
 *
 * vec/syscall_regs.c — syscall 返回路径寄存器画像（审查工具/回归探针）
 *
 * 背景：现场内核实测 syscall 返回会清零 caller-saved t0-t8（QEMU 保持原值），
 * 导致「跨 syscall 使用 t 寄存器」的代码在现场崩（探针与 rt 均已防御）。
 * 本探针一次性画像 syscall 保存/恢复的完整 GPR 范围，钉死内核 entry 的行为：
 *
 *   step 1：设置已知标记 → sched_yield → 逐寄存器读回比对
 *           （a0 期望=0 返回值；a7 期望=124 syscall 号；其余期望=标记）
 *   step 2：sp 前后一致性（sp 在桩内被 push/pop，出栈后必须还原）
 *
 * 判定：kind='G'，idx=寄存器号（LoongArch r 编号），runner 显示 FAIL(gpr)。
 * 旧世界内核上 t0-t8 的 FAIL 属预期（内核行为证据，非探针错误）。
 */
#include "probe_c.h"

#define REG_MARK 0x5A5A5A5A5A5A5A5Aull

/* ==== BEGIN fn=probe_regs_round ==== */
/* 汇编桩：读回区 out[0..29]，原值区 out[30..59]，out[60]=sp原值，out[61]=sp读回
 * 寄存器序（idx）：ra,tp,fp,a0,a1-a7,t0-t8,s0-s9（共 30，sp 不在其中） */
__asm__(
    "    .text\n"
    "    .globl probe_regs_round\n"
    "    .type  probe_regs_round,@function\n"
    "probe_regs_round:\n"
    "    st.d   $sp, $a0, 60*8\n"        /* sp 原值（push 前） */
    "    addi.d $sp, $sp, -272\n"
    "    st.d   $a0, $sp, 0\n"           /* out 指针 */
    /* 原值区 out[30..59] */
    "    st.d   $ra, $a0, 30*8\n"
    "    st.d   $tp, $a0, 31*8\n"
    "    st.d   $fp, $a0, 32*8\n"
    "    st.d   $a0, $a0, 33*8\n"
    "    st.d   $a1, $a0, 34*8\n"
    "    st.d   $a2, $a0, 35*8\n"
    "    st.d   $a3, $a0, 36*8\n"
    "    st.d   $a4, $a0, 37*8\n"
    "    st.d   $a5, $a0, 38*8\n"
    "    st.d   $a6, $a0, 39*8\n"
    "    st.d   $a7, $a0, 40*8\n"
    "    st.d   $s0, $a0, 41*8\n"
    "    st.d   $s1, $a0, 42*8\n"
    "    st.d   $s2, $a0, 43*8\n"
    "    st.d   $s3, $a0, 44*8\n"
    "    st.d   $s4, $a0, 45*8\n"
    "    st.d   $s5, $a0, 46*8\n"
    "    st.d   $s6, $a0, 47*8\n"
    "    st.d   $s7, $a0, 48*8\n"
    "    st.d   $s8, $a0, 49*8\n"
    "    st.d   $s9, $a0, 50*8\n"
    /* 标记（sp 除外；a7 随后被 syscall 号覆盖属预期） */
    "    li.d   $ra, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $tp, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $fp, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a1, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a2, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a3, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a4, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a5, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a6, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $a7, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t0, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t1, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t2, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t3, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t4, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t5, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t6, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t7, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $t8, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s0, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s1, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s2, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s3, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s4, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s5, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s6, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s7, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s8, 0x5A5A5A5A5A5A5A5A\n"
    "    li.d   $s9, 0x5A5A5A5A5A5A5A5A\n"
    /* sched_yield(124)：无副作用，a1-a6 垃圾值不被读取 */
    "    li.w   $a7, 124\n"
    "    syscall 0\n"
    /* 读回 → 栈（st.d 不改源寄存器） */
    "    st.d   $ra, $sp, 8\n"
    "    st.d   $tp, $sp, 16\n"
    "    st.d   $fp, $sp, 24\n"
    "    st.d   $a0, $sp, 32\n"
    "    st.d   $a1, $sp, 40\n"
    "    st.d   $a2, $sp, 48\n"
    "    st.d   $a3, $sp, 56\n"
    "    st.d   $a4, $sp, 64\n"
    "    st.d   $a5, $sp, 72\n"
    "    st.d   $a6, $sp, 80\n"
    "    st.d   $a7, $sp, 88\n"
    "    st.d   $t0, $sp, 96\n"
    "    st.d   $t1, $sp, 104\n"
    "    st.d   $t2, $sp, 112\n"
    "    st.d   $t3, $sp, 120\n"
    "    st.d   $t4, $sp, 128\n"
    "    st.d   $t5, $sp, 136\n"
    "    st.d   $t6, $sp, 144\n"
    "    st.d   $t7, $sp, 152\n"
    "    st.d   $t8, $sp, 160\n"
    "    st.d   $s0, $sp, 168\n"
    "    st.d   $s1, $sp, 176\n"
    "    st.d   $s2, $sp, 184\n"
    "    st.d   $s3, $sp, 192\n"
    "    st.d   $s4, $sp, 200\n"
    "    st.d   $s5, $sp, 208\n"
    "    st.d   $s6, $sp, 216\n"
    "    st.d   $s7, $sp, 224\n"
    "    st.d   $s8, $sp, 232\n"
    "    st.d   $s9, $sp, 240\n"
    /* 栈 → out[0..29]（t0/t1 做临时，值已存栈） */
    "    ld.d   $t0, $sp, 0\n"
    "    ld.d   $t1, $sp, 8\n"
    "    st.d   $t1, $t0, 0*8\n"
    "    ld.d   $t1, $sp, 16\n"
    "    st.d   $t1, $t0, 1*8\n"
    "    ld.d   $t1, $sp, 24\n"
    "    st.d   $t1, $t0, 2*8\n"
    "    ld.d   $t1, $sp, 32\n"
    "    st.d   $t1, $t0, 3*8\n"
    "    ld.d   $t1, $sp, 40\n"
    "    st.d   $t1, $t0, 4*8\n"
    "    ld.d   $t1, $sp, 48\n"
    "    st.d   $t1, $t0, 5*8\n"
    "    ld.d   $t1, $sp, 56\n"
    "    st.d   $t1, $t0, 6*8\n"
    "    ld.d   $t1, $sp, 64\n"
    "    st.d   $t1, $t0, 7*8\n"
    "    ld.d   $t1, $sp, 72\n"
    "    st.d   $t1, $t0, 8*8\n"
    "    ld.d   $t1, $sp, 80\n"
    "    st.d   $t1, $t0, 9*8\n"
    "    ld.d   $t1, $sp, 88\n"
    "    st.d   $t1, $t0, 10*8\n"
    "    ld.d   $t1, $sp, 96\n"
    "    st.d   $t1, $t0, 11*8\n"
    "    ld.d   $t1, $sp, 104\n"
    "    st.d   $t1, $t0, 12*8\n"
    "    ld.d   $t1, $sp, 112\n"
    "    st.d   $t1, $t0, 13*8\n"
    "    ld.d   $t1, $sp, 120\n"
    "    st.d   $t1, $t0, 14*8\n"
    "    ld.d   $t1, $sp, 128\n"
    "    st.d   $t1, $t0, 15*8\n"
    "    ld.d   $t1, $sp, 136\n"
    "    st.d   $t1, $t0, 16*8\n"
    "    ld.d   $t1, $sp, 144\n"
    "    st.d   $t1, $t0, 17*8\n"
    "    ld.d   $t1, $sp, 152\n"
    "    st.d   $t1, $t0, 18*8\n"
    "    ld.d   $t1, $sp, 160\n"
    "    st.d   $t1, $t0, 19*8\n"
    "    ld.d   $t1, $sp, 168\n"
    "    st.d   $t1, $t0, 20*8\n"
    "    ld.d   $t1, $sp, 176\n"
    "    st.d   $t1, $t0, 21*8\n"
    "    ld.d   $t1, $sp, 184\n"
    "    st.d   $t1, $t0, 22*8\n"
    "    ld.d   $t1, $sp, 192\n"
    "    st.d   $t1, $t0, 23*8\n"
    "    ld.d   $t1, $sp, 200\n"
    "    st.d   $t1, $t0, 24*8\n"
    "    ld.d   $t1, $sp, 208\n"
    "    st.d   $t1, $t0, 25*8\n"
    "    ld.d   $t1, $sp, 216\n"
    "    st.d   $t1, $t0, 26*8\n"
    "    ld.d   $t1, $sp, 224\n"
    "    st.d   $t1, $t0, 27*8\n"
    "    ld.d   $t1, $sp, 232\n"
    "    st.d   $t1, $t0, 28*8\n"
    "    ld.d   $t1, $sp, 240\n"
    "    st.d   $t1, $t0, 29*8\n"
    /* 恢复原值（callee-saved + ra/tp/fp/a1-a7；sp pop 后记录读回值） */
    "    ld.d   $tp, $t0, 31*8\n"
    "    ld.d   $fp, $t0, 32*8\n"
    "    ld.d   $a1, $t0, 34*8\n"
    "    ld.d   $a2, $t0, 35*8\n"
    "    ld.d   $a3, $t0, 36*8\n"
    "    ld.d   $a4, $t0, 37*8\n"
    "    ld.d   $a5, $t0, 38*8\n"
    "    ld.d   $a6, $t0, 39*8\n"
    "    ld.d   $a7, $t0, 40*8\n"
    "    ld.d   $s0, $t0, 41*8\n"
    "    ld.d   $s1, $t0, 42*8\n"
    "    ld.d   $s2, $t0, 43*8\n"
    "    ld.d   $s3, $t0, 44*8\n"
    "    ld.d   $s4, $t0, 45*8\n"
    "    ld.d   $s5, $t0, 46*8\n"
    "    ld.d   $s6, $t0, 47*8\n"
    "    ld.d   $s7, $t0, 48*8\n"
    "    ld.d   $s8, $t0, 49*8\n"
    "    ld.d   $s9, $t0, 50*8\n"
    "    addi.d $sp, $sp, 272\n"
    "    st.d   $sp, $t0, 61*8\n"        /* sp 读回（pop 后） */
    "    ld.d   $ra, $t0, 30*8\n"
    "    ld.d   $a0, $t0, 33*8\n"
    /* t0-t8 为 caller-saved，函数返回后 GCC 不期待其值，无需恢复 */
    "    jr     $ra\n"
    "    .size  probe_regs_round, .-probe_regs_round\n"
);
/* ==== END fn=probe_regs_round ==== */

extern void probe_regs_round(u64 *out);

/* idx → 寄存器号（runner 报 FAIL(gpr) step=1 rN） */
static const u8 g_regno[30] = {
    1, 2, 21, 4, 5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20,
    22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
};

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    u64 out[64];
    unsigned i;

    for (i = 0; i < 64; i++)
        out[i] = 0;

    probe_regs_round(out);

    /* 汇总差异位图：bit i 对应 g_regno[i]（一次拿全画像，probe_fail 只能报一条）
     * 解读：bit0=r1 ra, bit1=r2 tp, bit2=r21 fp, bit3=r4 a0, bit4..10=a1..a7,
     *       bit11..19=t0..t8, bit20..29=s0..s9；idx=差异个数 */
    u64 diff = 0;
    unsigned cnt = 0;
    for (i = 0; i < 30; i++) {
        u64 expect;
        if (i == 3)            /* a0：sched_yield 返回 0 */
            expect = 0;
        else if (i == 10)      /* a7：syscall 号寄存器，内核按号执行 */
            expect = 124;
        else
            expect = REG_MARK;
        if (expect != out[i]) {
            diff |= 1ull << i;
            cnt++;
        }
    }
    if (diff)
        probe_fail('G', 1, cnt, diff, 0);

    /* sp：出栈后必须与进入时一致 */
    if (out[60] != out[61])
        probe_fail('G', 2, 3, out[60], out[61]);

    return 0;
}
/* ==== END fn=probe ==== */
