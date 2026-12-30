/* SPDX-License-Identifier: MIT
 *
 * two/xvld_xvst.S — 两指令：xvld $xr0,$a1,0 → xvst $xr0,$a3,0（向量拷贝）
 * 读方向的内容正确性由本探针承担：源缓冲填固定图案，落地到 g_buf2 后逐 qword 比对。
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
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvld      $xr0, $a1, 0
    STEP_POST 1
    CE
    STEP_DIFF 1

    la.local $a1, g_buf
    la.local $a3, g_buf2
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

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
