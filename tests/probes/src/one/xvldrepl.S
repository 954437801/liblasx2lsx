/* SPDX-License-Identifier: MIT
 *
 * one/xvldrepl.S — 单指令：xvldrepl.d $xr0, $a1, 0（0x321000a0，广播读）
 * 只判不崩、GPR 不变、源内存未被误写。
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
    xvldrepl.d $xr0, $a1, 0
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
    xvldrepl.d $xr0, $a1, 0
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
