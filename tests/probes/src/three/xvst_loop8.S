/* SPDX-License-Identifier: MIT
 *
 * three/xvst_loop8.S — 循环体：xvst 同基址连续 8 次（每次基址自增 32）
 * 覆盖 g_buf_loop 的 256B（32B × 8），guard 区 256..320 保持 0xAA。
 * cold（步骤 1）与 hot（步骤 2）执行同一个 8 次循环体，用于验证块级
 * 翻译在不同阶段被重复进入时，循环内地址自增的记账是否仍然正确。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    xvldi     $xr0, 0

    /* ---- 步骤 1：cold，循环 8 次 ---- */
    FILL_AA_BUF g_buf_loop, 40
    la.local $a1, g_buf_loop
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    li.d      $r30, 8
1:
    xvst      $xr0, $a1, 0
    addi.d    $a1, $a1, 32
    addi.d    $r30, $r30, -1
    bnez      $r30, 1b
    STEP_POST 1
    CE
    STEP_DIFF_N 1, 5          /* $a1 是循环内正当自增，跳过 r5 */
    EXP_ZERO32_B g_buf_loop, 0,   1
    EXP_ZERO32_B g_buf_loop, 32,  1
    EXP_ZERO32_B g_buf_loop, 64,  1
    EXP_ZERO32_B g_buf_loop, 96,  1
    EXP_ZERO32_B g_buf_loop, 128, 1
    EXP_ZERO32_B g_buf_loop, 160, 1
    EXP_ZERO32_B g_buf_loop, 192, 1
    EXP_ZERO32_B g_buf_loop, 224, 1
    EXP_AA_B     g_buf_loop, 256, 1   /* guard：第 9 次写不存在 */
    EXP_AA_B     g_buf_loop, 312, 1

    /* ---- 步骤 2：hot，同一循环体再跑一次 ---- */
    FILL_AA_BUF g_buf_loop, 40
    la.local $a1, g_buf_loop
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    li.d      $r30, 8
2:
    xvst      $xr0, $a1, 0
    addi.d    $a1, $a1, 32
    addi.d    $r30, $r30, -1
    bnez      $r30, 2b
    STEP_POST 2
    HE
    STEP_DIFF_N 2, 5
    EXP_ZERO32_B g_buf_loop, 0,   2
    EXP_ZERO32_B g_buf_loop, 32,  2
    EXP_ZERO32_B g_buf_loop, 64,  2
    EXP_ZERO32_B g_buf_loop, 96,  2
    EXP_ZERO32_B g_buf_loop, 128, 2
    EXP_ZERO32_B g_buf_loop, 160, 2
    EXP_ZERO32_B g_buf_loop, 192, 2
    EXP_ZERO32_B g_buf_loop, 224, 2
    EXP_AA_B     g_buf_loop, 256, 2
    EXP_AA_B     g_buf_loop, 312, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
