/* SPDX-License-Identifier: MIT
 *
 * one/xvpickve2gr.S — 单指令：xvpickve2gr.d $a0, $xr0, 0（0x76efe004，向量→通用寄存器）
 * 该指令本来就写 $a0，所以 GPR 比对跳过 r4；其余寄存器与内存必须不变。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvpickve2gr.d $a0, $xr0, 0
    STEP_POST 1
    CE
    STEP_DIFF_N 1, 4
    EXP_AA 0, 1
    EXP_AA 32, 1
    EXP_AA 64, 1

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    xvpickve2gr.d $a0, $xr0, 0
    STEP_POST 2
    HE
    STEP_DIFF_N 2, 4
    EXP_AA 0, 2
    EXP_AA 32, 2
    EXP_AA 64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
