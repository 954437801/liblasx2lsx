/* SPDX-License-Identifier: MIT
 *
 * two/xvst_xvst.S — 两指令：xvst $xr0,$a1,0 → xvst $xr0,$a1,32（同基址两次写）
 * 第二次执行同一条指令，走已生成的片段/块（hot 语义），用于暴露缓存复用错误。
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
    EXP_ZERO32 0, 2
    EXP_ZERO32 32, 2
    EXP_AA     64, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
