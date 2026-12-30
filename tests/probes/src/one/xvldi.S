/* SPDX-License-Identifier: MIT
 *
 * one/xvldi.S — 单指令：xvldi $xr0, 0（0x77e00000，常量置向量）
 * 基线探针：只写向量寄存器，不动通用寄存器，也不访存。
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
    xvldi     $xr0, 0
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_AA 0, 1
    EXP_AA 32, 1
    EXP_AA 64, 1

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    xvldi     $xr0, 0
    STEP_POST 2
    HE
    STEP_DIFF 2
    EXP_AA 0, 2
    EXP_AA 32, 2
    EXP_AA 64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
