/* SPDX-License-Identifier: MIT
 *
 * two/xvstx_ldd.S — 两指令：xvstx $xr0,$a1,$a2 → ld.d $a0,$a1,0
 * 索引存储之后用同一个基址做标量读；ld.d 本来写 $a0，GPR 比对跳过 r4。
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
    li.w     $a2, 32
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvstx     $xr0, $a1, $a2
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_ZERO32 32, 1

    la.local $a1, g_buf
    li.w     $a2, 32
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    ld.d      $a0, $a1, 0
    STEP_POST 2
    CE
    STEP_DIFF_N 2, 4
    EXP_AA     0, 2
    EXP_ZERO32 32, 2
    EXP_AA     64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
