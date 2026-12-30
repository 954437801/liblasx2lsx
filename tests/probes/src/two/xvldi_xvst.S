/* SPDX-License-Identifier: MIT
 *
 * two/xvldi_xvst.S — 两指令：xvldi $xr0,0 → xvst $xr0,$a1,32
 * 常量置位之后立刻存出；验证落点与未波及区域。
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

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
