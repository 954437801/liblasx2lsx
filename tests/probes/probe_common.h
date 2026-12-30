/* SPDX-License-Identifier: MIT
 *
 * probe_common.h — 程序级指令探针公共宏（单指令 / 两指令 / 三指令共用）
 *
 * 目标环境：musl 用户态 + lasx2lsx.ko 内核态翻译（3B6000M / 2K3000）。
 * 形态：-nostdlib 静态、ET_EXEC、零 libc 依赖，只走 write/exit_group。
 *
 * 标记（fd=3 单字节）：
 *   'A' 启动            '1'/'2'/'3' 第 k 步开始（cold 与 hot 两阶段都复用）
 *   'G' 该步执行前 GPR 快照已落盘
 *   'B'/'E' cold 阶段本步目标指令前/后      'b'/'e' hot 阶段同位置
 *   'X' 其后紧跟 96 字节操作数缓冲原样 dump
 *   'P' PASS
 *   'F' FAIL，随后 24 字节记录：
 *         [0]='F' [1]=kind('G'/'D') [2]=step [3]=idx [8..15]=pre/期望 [16..23]=post/实际
 *
 * 退出码：0 PASS；1 结果错或 GPR 污染；132 未接管（真实 SIGILL）。
 */
    .set SYS_write, 64
    .set SYS_exit_group, 94

    .set M_START, 65        /* 'A' */
    .set M_GPR_PRE, 71      /* 'G' */
    .set M_COLD_BEGIN, 66   /* 'B' */
    .set M_COLD_END, 69     /* 'E' */
    .set M_HOT_BEGIN, 98    /* 'b' */
    .set M_HOT_END, 101     /* 'e' */
    .set M_PASS, 80         /* 'P' */
    .set KIND_GPR, 71       /* 'G' */
    .set KIND_DATA, 68      /* 'D' */

    .set PROBE_BUF_SIZE, 96

/* 向 fd=3 写一个标记字节；只用 a0/a1/a2/a7 与 r30/r31，调用方配合 RESTORE 使用 */
    .macro MARK ch
        la.local $r30, g_mark
        li.w     $r31, \ch
        st.b     $r31, $r30, 0
        move     $a1, $r30
        li.w     $a0, 3
        li.w     $a2, 1
        li.w     $a7, SYS_write
        syscall  0
    .endm

/* 32 个通用寄存器快照到 dst（每寄存器 8 字节；r30 是探针寻址暂存，不入快照） */
    .macro SNAP dst
        la.local $r30, \dst
        st.d $r0,  $r30, 0
        st.d $r1,  $r30, 8
        st.d $r2,  $r30, 16
        st.d $r3,  $r30, 24
        st.d $r4,  $r30, 32
        st.d $r5,  $r30, 40
        st.d $r6,  $r30, 48
        st.d $r7,  $r30, 56
        st.d $r8,  $r30, 64
        st.d $r9,  $r30, 72
        st.d $r10, $r30, 80
        st.d $r11, $r30, 88
        st.d $r12, $r30, 96
        st.d $r13, $r30, 104
        st.d $r14, $r30, 112
        st.d $r15, $r30, 120
        st.d $r16, $r30, 128
        st.d $r17, $r30, 136
        st.d $r18, $r30, 144
        st.d $r19, $r30, 152
        st.d $r20, $r30, 160
        st.d $r21, $r30, 168
        st.d $r22, $r30, 176
        st.d $r23, $r30, 184
        st.d $r24, $r30, 192
        st.d $r25, $r30, 200
        st.d $r26, $r30, 208
        st.d $r27, $r30, 216
        st.d $r28, $r30, 224
        st.d $r29, $r30, 232
        st.d $r31, $r30, 248
    .endm

/* 把快照 src 原样写回寄存器：抵消 MARK 对 a0..a7/r30/r31 的破坏，
 * 使「目标指令执行时的寄存器状态」与快照严格一致。 */
    .macro RESTORE src
        la.local $r30, \src
        ld.d $r1,  $r30, 8
        ld.d $r2,  $r30, 16
        ld.d $r3,  $r30, 24
        ld.d $r4,  $r30, 32
        ld.d $r5,  $r30, 40
        ld.d $r6,  $r30, 48
        ld.d $r7,  $r30, 56
        ld.d $r8,  $r30, 64
        ld.d $r9,  $r30, 72
        ld.d $r10, $r30, 80
        ld.d $r11, $r30, 88
        ld.d $r12, $r30, 96
        ld.d $r13, $r30, 104
        ld.d $r14, $r30, 112
        ld.d $r15, $r30, 120
        ld.d $r16, $r30, 128
        ld.d $r17, $r30, 136
        ld.d $r18, $r30, 144
        ld.d $r19, $r30, 152
        ld.d $r20, $r30, 160
        ld.d $r21, $r30, 168
        ld.d $r22, $r30, 176
        ld.d $r23, $r30, 184
        ld.d $r24, $r30, 192
        ld.d $r25, $r30, 200
        ld.d $r26, $r30, 208
        ld.d $r27, $r30, 216
        ld.d $r28, $r30, 224
        ld.d $r29, $r30, 232
        ld.d $r31, $r30, 248
    .endm

/* 填 0xAA 到整个操作数缓冲（用于识别写错位置 / 写错长度） */
    .macro FILL_AA
        la.local $r30, g_buf
        li.d $r31, 0xAAAAAAAAAAAAAAAA
        st.d $r31, $r30, 0
        st.d $r31, $r30, 8
        st.d $r31, $r30, 16
        st.d $r31, $r30, 24
        st.d $r31, $r30, 32
        st.d $r31, $r30, 40
        st.d $r31, $r30, 48
        st.d $r31, $r30, 56
        st.d $r31, $r30, 64
        st.d $r31, $r30, 72
        st.d $r31, $r30, 80
        st.d $r31, $r30, 88
    .endm

/* 用固定图案填 g_buf（拷贝类探针用），g_buf2 填 0xAA 作为"未写"的对照 */
    .macro FILL_PAT
        la.local $r30, g_buf
        li.d $r31, 0x0011223344556677
        st.d $r31, $r30, 0
        li.d $r31, 0x8899AABBCCDDEEFF
        st.d $r31, $r30, 8
        li.d $r31, 0x0123456789ABCDEF
        st.d $r31, $r30, 16
        li.d $r31, 0xFEDCBA9876543210
        st.d $r31, $r30, 24
        li.d $r31, 0x1111111111111111
        st.d $r31, $r30, 32
        li.d $r31, 0x2222222222222222
        st.d $r31, $r30, 40
        li.d $r31, 0x3333333333333333
        st.d $r31, $r30, 48
        li.d $r31, 0x4444444444444444
        st.d $r31, $r30, 56
        li.d $r31, 0xAAAAAAAAAAAAAAAA
        st.d $r31, $r30, 64
        st.d $r31, $r30, 72
        st.d $r31, $r30, 80
        st.d $r31, $r30, 88
        la.local $r30, g_buf2
        li.d $r31, 0xAAAAAAAAAAAAAAAA
        st.d $r31, $r30, 0
        st.d $r31, $r30, 8
        st.d $r31, $r30, 16
        st.d $r31, $r30, 24
        st.d $r31, $r30, 32
        st.d $r31, $r30, 40
        st.d $r31, $r30, 48
        st.d $r31, $r30, 56
    .endm

/* 用 0xAA 填满任意缓冲：\buf 起始、\nq 为 8 字节字数（用于 256B 循环区 / 8KB 跨页区） */
    .macro FILL_AA_BUF buf, nq
        la.local $r30, \buf
        li.d     $r31, 0xAAAAAAAAAAAAAAAA
        li.d     $r20, 0
        li.d     $r21, \nq
9:
        st.d     $r31, $r30, 0
        addi.d   $r30, $r30, 8
        addi.d   $r20, $r20, 1
        blt      $r20, $r21, 9b
    .endm

/* 失败：写 [F][kind][step][idx][pre][post] 到 fd=3 并 exit(1)。
 * 进入时要求 r12=idx、r13=pre/期望、r14=post/实际。 */
    .macro FAIL kind, step
        la.local $r30, g_rec
        li.w     $r31, 70              /* 'F' */
        st.b     $r31, $r30, 0
        li.w     $r31, \kind
        st.b     $r31, $r30, 1
        li.w     $r31, \step
        st.b     $r31, $r30, 2
        st.b     $r12, $r30, 3        /* idx 低 8 位：兼容旧解析 */
        st.w     $r12, $r30, 4        /* idx 完整 32 位：跨页偏移可能 > 255 */
        st.d     $r13, $r30, 8
        st.d     $r14, $r30, 16
        move     $a1, $r30
        li.w     $a0, 3
        li.w     $a2, 24
        li.w     $a7, SYS_write
        syscall  0
        li.w     $a0, 1
        li.w     $a7, SYS_exit_group
        syscall  0
    .endm

    .macro EXIT code
        li.w $a0, \code
        li.w $a7, SYS_exit_group
        syscall 0
    .endm

/* 把整个操作数缓冲（96B）原样写到 fd=3：标记 'X' 后紧跟 96 字节 */
    .macro DUMP_BUF
        MARK     88
        la.local $a1, g_buf
        li.w     $a0, 3
        li.w     $a2, PROBE_BUF_SIZE
        li.w     $a7, SYS_write
        syscall  0
    .endm

/* 一步的开始：执行前 GPR 快照 → 步骤号标记 → 押抵消标记写入的寄存器扰动。
 * 必须先快照再标记：MARK 会用 a0/a1/a2/a7 发系统调用，后快照会把被污染的
 * $a1 当成真实基址存下来。 */
    .macro STEP_PRE step
        SNAP     g_pre\step
        MARK     \step+48
        MARK     M_GPR_PRE
        RESTORE  g_pre\step
    .endm

    .macro STEP_POST step
        SNAP     g_post\step
    .endm

/* 逐寄存器比对 g_pre<step> / g_post<step>（跳过 r30 暂存），首个不一致即报 GPR 错 */
    .macro STEP_DIFF step
        la.local $r30, g_pre\step
        la.local $r31, g_post\step
        li.d     $r12, 0
11:
        li.d     $r13, 30
        beq      $r12, $r13, 12f
        slli.d   $r14, $r12, 3
        add.d    $r15, $r30, $r14
        add.d    $r16, $r31, $r14
        ld.d     $r17, $r15, 0
        ld.d     $r18, $r16, 0
        bne      $r17, $r18, 13f
12:
        addi.d   $r12, $r12, 1
        li.d     $r13, 32
        blt      $r12, $r13, 11b
        b        14f
13:
        move     $r13, $r17
        move     $r14, $r18
        FAIL     KIND_GPR, \step
14:
    .endm

/* 同 STEP_DIFF，但额外跳过「本步正当写入」的目标通用寄存器（如 xvpickve2gr 的 $a0） */
    .macro STEP_DIFF_N step, skipreg
        la.local $r30, g_pre\step
        la.local $r31, g_post\step
        li.d     $r12, 0
15:
        li.d     $r13, 30
        beq      $r12, $r13, 16f
        li.d     $r13, \skipreg
        beq      $r12, $r13, 16f
        slli.d   $r14, $r12, 3
        add.d    $r15, $r30, $r14
        add.d    $r16, $r31, $r14
        ld.d     $r17, $r15, 0
        ld.d     $r18, $r16, 0
        bne      $r17, $r18, 17f
16:
        addi.d   $r12, $r12, 1
        li.d     $r13, 32
        blt      $r12, $r13, 15b
        b        18f
17:
        move     $r13, $r17
        move     $r14, $r18
        FAIL     KIND_GPR, \step
18:
    .endm

/* 阶段标记：cold 用 B/E，hot 用 b/e */
    .macro CB
        MARK M_COLD_BEGIN
    .endm
    .macro CE
        MARK M_COLD_END
    .endm
    .macro HB
        MARK M_HOT_BEGIN
    .endm
    .macro HE
        MARK M_HOT_END
    .endm

/* 期望 g_buf[off..off+8) == 0xAAAAAAAAAAAAAAAA
 * 失败记录约定：r12=idx(这里用偏移)、r13=期望、r14=实际 */
    .macro EXP_AA off, step
        la.local $r30, g_buf
        ld.d     $r14, $r30, \off
        li.d     $r13, 0xAAAAAAAAAAAAAAAA
        beq      $r14, $r13, 21f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
21:
    .endm

/* 期望 g_buf[off..off+8) 全零（xvstelm 单元素落地） */
    .macro EXP_ZERO8 off, step
        la.local $r30, g_buf
        ld.d     $r14, $r30, \off
        li.d     $r13, 0
        beq      $r14, $r13, 20f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
20:
    .endm

/* 期望 g_buf[off..off+32) 全零（一次向量存储的落地结果） */
    .macro EXP_ZERO32 off, step
        la.local $r30, g_buf
        ld.d     $r14, $r30, \off
        ld.d     $r15, $r30, \off+8
        or       $r14, $r14, $r15
        ld.d     $r15, $r30, \off+16
        or       $r14, $r14, $r15
        ld.d     $r15, $r30, \off+24
        or       $r14, $r14, $r15
        li.d     $r13, 0
        beq      $r14, $r13, 22f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
22:
    .endm

/* 期望 g_buf2[off..off+8) == g_buf[off..off+8)（拷贝结果逐 qword 相等） */
    .macro EXP_EQ8 off, step
        la.local $r30, g_buf
        ld.d     $r13, $r30, \off
        la.local $r30, g_buf2
        ld.d     $r14, $r30, \off
        beq      $r14, $r13, 23f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
23:
    .endm

/* 期望 g_buf[off..off+8) == 标量立即数 0x1122334455667788（st.d 落地校验） */
    .macro EXP_CONST8 off, step
        la.local $r30, g_buf
        ld.d     $r14, $r30, \off
        li.d     $r13, 0x1122334455667788
        beq      $r14, $r13, 24f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
24:
    .endm

/* ---------------------------------------------------------------
 * 以下为「目标缓冲由调用方指定」版本，供 g_buf_loop（循环区）与
 * g_buf_page（跨页区）复用，语义与同名 g_buf 版本一致。
 * ------------------------------------------------------------- */

/* 期望 \buf[off..off+8) == 0xAAAAAAAAAAAAAAAA */
    .macro EXP_AA_B buf, off, step
        la.local $r30, \buf+\off
        ld.d     $r14, $r30, 0
        li.d     $r13, 0xAAAAAAAAAAAAAAAA
        beq      $r14, $r13, 40f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
40:
    .endm

/* 期望 \buf[off..off+8) 全零 */
    .macro EXP_ZERO8_B buf, off, step
        la.local $r30, \buf+\off
        ld.d     $r14, $r30, 0
        li.d     $r13, 0
        beq      $r14, $r13, 41f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
41:
    .endm

/* 期望 \buf[off..off+32) 全零（跨页时 4 个 qword 可跨页读） */
    .macro EXP_ZERO32_B buf, off, step
        la.local $r30, \buf+\off
        ld.d     $r14, $r30, 0
        ld.d     $r15, $r30, 8
        or       $r14, $r14, $r15
        ld.d     $r15, $r30, 16
        or       $r14, $r14, $r15
        ld.d     $r15, $r30, 24
        or       $r14, $r14, $r15
        li.d     $r13, 0
        beq      $r14, $r13, 42f
        li.d     $r12, \off
        FAIL     KIND_DATA, \step
42:
    .endm
