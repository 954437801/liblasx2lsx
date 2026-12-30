/* SPDX-License-Identifier: MIT
 *
 * two/xvld_xvpick.S — 两指令：xvld $xr0,$a1,0 → xvpickve2gr.d $a0,$xr0,0
 * 读入后用标量把 lane0 取回：内容正确性可判定（$a0 必须等于 g_buf 的第一个 qword）。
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
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvld      $xr0, $a1, 0
    STEP_POST 1
    CE
    STEP_DIFF 1

    la.local $a1, g_buf
    STEP_PRE  2
    CB
    RESTORE   g_pre2
    xvpickve2gr.d $a0, $xr0, 0
    STEP_POST 2
    move     $r25, $a0          /* MARK 会用 a0 发系统调用，先把结果寄存 */
    CE
    STEP_DIFF_N 2, 4
    /* $r25 必须等于 g_buf[0..8) = 0x0011223344556677 */
    la.local $r30, g_buf
    ld.d     $r13, $r30, 0
    li.d     $r12, 4
    beq      $r25, $r13, 31f
    move     $r14, $r25
    FAIL     KIND_DATA, 2
31:
    /* 源缓冲是 FILL_PAT 图案，不能拿 0xAA 当期望；只确认第二个 qword 未被误写 */
    la.local $r30, g_buf
    ld.d     $r14, $r30, 8
    li.d     $r13, 0x8899AABBCCDDEEFF
    beq      $r14, $r13, 33f
    li.d     $r12, 8
    FAIL     KIND_DATA, 2
33:

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
