/* SPDX-License-Identifier: MIT
 *
 * one/xvst.S — 单指令：xvst $xr0, $a1, 32（0x2cc080a0，与现场 dmesg 一致）
 * 步骤 1：xvldi 归零（基线，隔离翻译路径本身）；步骤 2：cold xvst；步骤 3：hot xvst
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    la.local $a1, g_buf
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvldi     $xr0, 0
    STEP_POST 1
    CE
    STEP_DIFF 1

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvst      $xr0, $a1, 32
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_ZERO32 32, 2
    EXP_AA     0, 2
    EXP_AA     64, 2

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  3
    HB
    RESTORE   g_pre3
    xvst      $xr0, $a1, 32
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
