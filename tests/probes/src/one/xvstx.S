/* SPDX-License-Identifier: MIT
 *
 * one/xvstx.S — 单指令：xvstx $xr0, $a1, $a2（0x384c18a0，索引存储族，现场 insn=384c1480 同族）
 * 索引存储同时依赖基址 $a1 与索引 $a2，任一被写坏都会落到错误地址。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    la.local $a1, g_buf
    li.w     $a2, 32
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvldi     $xr0, 0
    STEP_POST 1
    CE
    STEP_DIFF 1

    FILL_AA
    la.local $a1, g_buf
    li.w     $a2, 32
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvstx     $xr0, $a1, $a2
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_ZERO32 32, 2
    EXP_AA     0, 2
    EXP_AA     64, 2

    FILL_AA
    la.local $a1, g_buf
    li.w     $a2, 32
    STEP_PRE  3
    HB
    RESTORE   g_pre3
    xvstx     $xr0, $a1, $a2
    STEP_POST 3
    HE
    STEP_DIFF 3
    EXP_ZERO32 32, 3
    EXP_AA     0, 3
    EXP_AA     64, 3

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
