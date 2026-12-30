/* SPDX-License-Identifier: MIT
 *
 * three/xvld_xvst_std.S — 三指令：xvld → xvst → st.d（最贴近现场崩溃形态）
 * 现场 rt 是在「向量访存之后、同一基址的标量访存」上崩在 0x20；这里把三段连起来，
 * 每段独立快照，能把污染定位到第几步。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    FILL_PAT
    la.local $a1, g_buf
    la.local $a3, g_buf2
    li.d     $a0, 0x1122334455667788
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvld      $xr0, $a1, 0
    STEP_POST 1
    CE
    STEP_DIFF 1

    la.local $a1, g_buf
    la.local $a3, g_buf2
    li.d     $a0, 0x1122334455667788
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvst      $xr0, $a3, 0
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_EQ8 0, 2
    EXP_EQ8 8, 2
    EXP_EQ8 16, 2
    EXP_EQ8 24, 2

    la.local $a1, g_buf
    li.d     $a0, 0x1122334455667788
    STEP_PRE  3
    CB
    RESTORE   g_pre3
    st.d      $a0, $a1, 64
    STEP_POST 3
    CE
    STEP_DIFF 3
    EXP_CONST8 64, 3
    EXP_AA     72, 3

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
