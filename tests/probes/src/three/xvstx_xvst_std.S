/* SPDX-License-Identifier: MIT
 *
 * three/xvstx_xvst_std.S — 三指令：xvstx(基址+索引) → xvst → st.d
 * 索引向量写 + 直接向量写 + 标量写，三条共享同一基址；现场崩在「向量写之后的标量写」。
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
    li.w     $a2, 0
    li.d     $a0, 0x1122334455667788
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvstx     $xr0, $a1, $a2
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_ZERO32 0, 1
    EXP_AA     32, 1

    la.local $a1, g_buf
    li.d     $a0, 0x1122334455667788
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
