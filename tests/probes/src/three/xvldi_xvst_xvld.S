/* SPDX-License-Identifier: MIT
 *
 * three/xvldi_xvst_xvld.S — 三指令：xvldi → xvst(buf+0) → xvld(buf+0)
 * 写后立刻读回同一地址：第三次访存与前两次共享基址，用于暴露地址复用/缓存错乱。
 * 读回结果不落地（落地需第四条指令），内容正确性看前两步的落盘结果。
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
    xvst      $xr0, $a1, 0
    STEP_POST 2
    CE
    STEP_DIFF 2
    EXP_ZERO32 0, 2
    EXP_AA     32, 2

    la.local $a1, g_buf
    STEP_PRE  3
    CB
    RESTORE   g_pre3
    xvld      $xr1, $a1, 0
    STEP_POST 3
    CE
    STEP_DIFF 3
    EXP_ZERO32 0, 3
    EXP_AA     64, 3

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
