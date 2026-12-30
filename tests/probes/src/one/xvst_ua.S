/* SPDX-License-Identifier: MIT
 *
 * one/xvst_ua.S — 单指令：xvst $xr0, $a1, 32，基址未对齐（$a1 = g_buf + 1）
 * 现场指纹：`xvst-suspect ... uc.gregs[5]=...a7`（尾字节非 32B 对齐）。
 * 硬件预期 SIGBUS(BUS_ADRERR)；仿真行为未知 —— 因此不做断言，直接 dump 缓冲看落点。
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
    addi.d    $a1, $a1, 1
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvst      $xr0, $a1, 32
    STEP_POST 1
    CE
    STEP_DIFF 1
    DUMP_BUF

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
