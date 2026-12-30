/* SPDX-License-Identifier: MIT
 *
 * one/xvldx.S — 单指令：xvldx $xr0, $a1, $a2（0x384818a0，索引读）
 * 与 two/xvstx_ldd 对照：读方向 + 索引寻址，只判不崩、GPR 不变、内存未被误写。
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
    li.w     $a2, 32
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvldx     $xr0, $a1, $a2
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_AA 0, 1
    EXP_AA 32, 1
    EXP_AA 64, 1

    FILL_AA
    la.local $a1, g_buf
    li.w     $a2, 32
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    xvldx     $xr0, $a1, $a2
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
