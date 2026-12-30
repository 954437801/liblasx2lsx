/* SPDX-License-Identifier: MIT
 *
 * one/xvld.S — 单指令：xvld $xr0, $a1, 32（0x2c8080a0）
 * 读方向：向量读结果必须落地才能比对（那就变成两指令），所以本探针只判
 * 「不崩 + GPR 不变 + 内存未被误写」；内容正确性由 two/xvld_xvst 承担。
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
    xvld      $xr0, $a1, 32
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_AA 0, 1
    EXP_AA 32, 1
    EXP_AA 64, 1

    FILL_AA
    la.local $a1, g_buf
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    xvld      $xr0, $a1, 32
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
