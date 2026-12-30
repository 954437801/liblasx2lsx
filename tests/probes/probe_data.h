/* SPDX-License-Identifier: MIT
 *
 * probe_data.h — 探针共用数据段（每个探针文件末尾 include）
 */
    .bss
    .balign 8
g_pre1:
    .zero 256
g_pre2:
    .zero 256
g_pre3:
    .zero 256
g_post1:
    .zero 256
g_post2:
    .zero 256
g_post3:
    .zero 256
    .balign 32
g_buf:
    .zero PROBE_BUF_SIZE
    .balign 32
g_buf2:
    .zero PROBE_BUF_SIZE
g_rec:
    .zero 24
g_mark:
    .zero 8

/* 循环区：8 次 xvst 覆盖 256B，另留 64B guard 验证不越界 */
    .balign 32
g_buf_loop:
    .zero 320

/* 跨页区：4KB 对齐 + 8KB，用于「基址在页尾前 8 字节、写 32B 跨页」 */
    .balign 4096
g_buf_page:
    .zero 8192

    .balign 64
g_stack:
    .zero 4096
g_stack_top:

    .section .note.GNU-stack,"",@progbits
