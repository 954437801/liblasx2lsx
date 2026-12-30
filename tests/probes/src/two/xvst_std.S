/* SPDX-License-Identifier: MIT
 *
 * two/xvst_std.S — 两指令：xvst $xr0,$a1,32 → st.d $a0,$a1,0（同基址）
 * 复刻现场形态：向量写之后立刻用同一个 $a1 做标量写；现场 rt 正是用被污染的
 * $a5(=r5) 做 stx.d 崩在 0x20。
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
    li.d     $a0, 0x1122334455667788
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvst      $xr0, $a1, 32
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_ZERO32 32, 1

    la.local $a1, g_buf
    li.d     $a0, 0x1122334455667788
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    st.d      $a0, $a1, 0
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_CONST8 0, 2
    EXP_AA     8, 2
    EXP_AA     64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
