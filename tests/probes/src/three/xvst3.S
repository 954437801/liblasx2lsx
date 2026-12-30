/* SPDX-License-Identifier: MIT
 *
 * three/xvst3.S — 三指令：xvst(buf+0) → xvst(buf+32) → xvst(buf+64)
 * 连续三条同基址向量写，第 2/3 条落在已翻译片段的复用路径上。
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
    xvst      $xr0, $a1, 0
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_ZERO32 0, 1
    EXP_AA     32, 1

    la.local $a1, g_buf
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvst      $xr0, $a1, 32
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_ZERO32 32, 2
    EXP_AA     64, 2

    la.local $a1, g_buf
    STEP_PRE  3
    CB
    RESTORE   g_pre3
    xvst      $xr0, $a1, 64
    STEP_POST 3
    CE
    STEP_DIFF 3
    EXP_ZERO32 0, 3
    EXP_ZERO32 32, 3
    EXP_ZERO32 64, 3

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
