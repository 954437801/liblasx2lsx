/* SPDX-License-Identifier: MIT
 *
 * three/xvst_pagecross.S — 基址落在 4KB 页尾前 8 字节，xvst 写 32B 跨页
 * 基址 = g_buf_page + 4088，向量写覆盖 [4088,4120)：
 *   前 8B 落在第 1 页尾（4088..4096），后 24B 落在第 2 页首（4096..4120）。
 * 硬件对非 32B 对齐的向量存储预期 BUS_ADRERR；仿真若按字节拆分则应精确落地。
 * 探针只判定「落点是否精确」，是否报错由退出码（135 SIGBUS）体现。
 */
#include "probe_common.h"

    .text
    .globl _start
/* ==== BEGIN fn=_start ==== */
_start:
    la.local $sp, g_stack_top
    MARK     M_START

    /* 页对齐自检：g_buf_page 必须 4KB 对齐，否则跨页结论不成立 */
    la.local $a1, g_buf_page
    andi     $r20, $a1, 0xfff
    beqz     $r20, 10f
    move     $r14, $a1
    li.d     $r13, 0
    li.d     $r12, 0
    FAIL     KIND_DATA, 0
10:

    xvldi     $xr0, 0

    /* ---- 步骤 1：cold，页尾前 8 字节起写 32B ---- */
    FILL_AA_BUF g_buf_page, 1024
    la.local $a1, g_buf_page+4088
    STEP_PRE  1
    CB
    RESTORE   g_pre1
    xvst      $xr0, $a1, 0
    STEP_POST 1
    CE
    STEP_DIFF 1
    EXP_AA_B     g_buf_page, 4072, 1   /* 写前 16B 未被波及 */
    EXP_AA_B     g_buf_page, 4080, 1
    EXP_ZERO8_B  g_buf_page, 4088, 1   /* 第 1 页尾 8B */
    EXP_ZERO8_B  g_buf_page, 4096, 1   /* 第 2 页首 24B */
    EXP_ZERO8_B  g_buf_page, 4104, 1
    EXP_ZERO8_B  g_buf_page, 4112, 1
    EXP_AA_B     g_buf_page, 4120, 1   /* 写后未被波及 */
    EXP_AA_B     g_buf_page, 4128, 1
    EXP_AA_B     g_buf_page, 0,    1   /* 页首与页内其余抽查 */
    EXP_AA_B     g_buf_page, 2048, 1
    EXP_AA_B     g_buf_page, 8184, 1

    /* ---- 步骤 2：hot，同一跨页写再执行一次 ---- */
    FILL_AA_BUF g_buf_page, 1024
    la.local $a1, g_buf_page+4088
    STEP_PRE  2
    HB
    RESTORE   g_pre2
    xvst      $xr0, $a1, 0
    STEP_POST 2
    HE
    STEP_DIFF 2
    EXP_ZERO8_B g_buf_page, 4088, 2
    EXP_ZERO8_B g_buf_page, 4096, 2
    EXP_ZERO8_B g_buf_page, 4104, 2
    EXP_ZERO8_B g_buf_page, 4112, 2
    EXP_AA_B    g_buf_page, 4080, 2
    EXP_AA_B    g_buf_page, 4120, 2

    MARK     M_PASS
    EXIT     0
/* ==== END fn=_start ==== */

#include "probe_data.h"
