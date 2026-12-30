/* SPDX-License-Identifier: MIT
 *
 * two/xvst_xvpick.S — 两指令：xvst $xr0,$a1,32 → xvpickve2gr.d $a0,$xr0,0
 * 存出之后用标量把 lane0 取回（前置步骤里 xvldi 已把 xr0 归零，故 $a0 必须为 0）。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    xvldi     $xr0, 0

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvst      $xr0, $a1, 32
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_ZERO32 32, 1

    la.local $a1, g_buf
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvpickve2gr.d $a0, $xr0, 0
    STEP_POST 2
    move     $r25, $a0          /* MARK 会用 a0 发系统调用，先把结果寄存 */
    CE
    STEP_DIFF_N 2, 4
    li.d     $r13, 0
    li.d     $r12, 4
    beq      $r25, $r13, 32f
    move     $r14, $r25
    FAIL     KIND_DATA, 2
32:
    EXP_AA 0, 2
    EXP_AA 64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
