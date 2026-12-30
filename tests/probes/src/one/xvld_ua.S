/* SPDX-License-Identifier: MIT
 *
 * one/xvld_ua.S — 单指令：xvld $xr0, $a1, 32，基址未对齐（$a1 = g_buf + 1）
 * 读方向的未对齐形态；只判不崩、GPR 不变、内存未被误写。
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
    addi.d    $a1, $a1, 1
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvld      $xr0, $a1, 32
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_AA 0, 1
    EXP_AA 32, 1
    EXP_AA 64, 1
    DUMP_BUF

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
