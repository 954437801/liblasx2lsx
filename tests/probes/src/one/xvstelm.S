/* SPDX-License-Identifier: MIT
 *
 * one/xvstelm.S — 单指令：xvstelm.d $xr0, $a1, 0, 0（0x331000a0，单元素存储）
 * xr0 已由 xvldi 归零，因此 buf[0..8) 应变为 0，其余必须仍是 0xAA。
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
    xvstelm.d $xr0, $a1, 0, 0
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_ZERO8 0, 2
    EXP_AA    8, 2
    EXP_AA    32, 2
    EXP_AA    88, 2

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  3
    HB
    RESTORE   g_pre3
    xvstelm.d $xr0, $a1, 0, 0
    STEP_POST 3
    HE
    STEP_DIFF 3
    EXP_ZERO8 0, 3
    EXP_AA    8, 3
    EXP_AA    32, 3
    EXP_AA    88, 3

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
