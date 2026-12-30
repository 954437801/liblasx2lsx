/* SPDX-License-Identifier: MIT
 *
 * vec/replay.c — 指令流回放探针（复现清单第 6 条）
 *
 * 把真实指令流（种子 = 现场 dmesg 历史指令 + 汇编器提取的典型编码，
 * 见 tmp/probe-replay/gen_seeds.sh）在 rt 接管下逐条回放，钉死两件事：
 *
 *   step 1：每条指令执行后，除该指令自身的 rd 目标外，操作数窗口寄存器
 *           必须被 trap 完整恢复（现场 rt-fault 基址被打成 0 即此失效形态）
 *   step 2：可回放条数下限（过滤器自检，防止全被跳过造成假绿）
 *
 * 安全策略（黑名单宁可跳过）：
 *   - 控制流 0x13-0x18 / 0x40-0x43、top8==0x00（syscall/nop/CSR/SCR/标量ALU
 *     混段）、CSR 0x04/0x06、jiscr 0x48：不执行
 *   - rj/rk 必须落在窗口允许集 {r1,r2,r3,r4-r11,r13-r18}（否则地址/索引野）
 *   - rd 不得破坏 sp(r3)/asm 临时(r12)/callee-saved(r19-r31)
 *
 * 执行模型：insn 写入 RWX slot（[insn][jr $ra]），bl 过去执行；
 * 窗口寄存器 = 基址值 g_buf+4096（imm±2048 安全）/ 目的值 g_dst+4096。
 */
#include "probe_c.h"
#include "probe_signal.h"
#include "replay_seeds.h"

#define NR_mprotect 226

static u8 g_buf[8192] PROBE_ALIGN32;
static u8 g_dst[8192] PROBE_ALIGN32;
/* 执行后寄存器快照（asm 写入，下标 = 寄存器号）；used：仅 asm 引用，防 -O1 删除 */
static u64 g_after[32] PROBE_USED;
/* RWX 执行槽页（mmap 动态分配；data 段 mprotect+PROT_EXEC 实测被拒 -EINVAL） */
static u8 *g_slot;

/* ==== BEGIN fn=replay_skip ==== */
static int replay_skip(u32 i)
{
    u32 t = i >> 24;
    if (t >= 0x13 && t <= 0x18) return 1;   /* jirl/bl/b/beq系/blt系 */
    if (t >= 0x40 && t <= 0x43) return 1;   /* bcnd */
    if (t == 0x00) return 1;                /* syscall/break/nop/CSR/SCR/标量ALU 混段 */
    if (t == 0x04 || t == 0x06) return 1;   /* mfcsr/mtcsr、csrrd/csrwr */
    if (t == 0x48) return 1;                /* jiscr0/jiscr1 */
    return 0;
}
/* ==== END fn=replay_skip ==== */

/* 窗口允许集：被 asm 设置的寄存器 + r3(sp，栈访问安全)。
 * r13 移出窗口用作执行返回点（jr $r13），r12 是 asm 临时，均不作操作数。 */
static int win_ok(unsigned r)
{
    if (r == 1 || r == 2 || r == 3) return 1;
    if (r >= 4 && r <= 11) return 1;
    if (r >= 14 && r <= 18) return 1;
    return 0;
}

/* ==== BEGIN fn=replay_exec_one ==== */
/* a0 = insn 字，a1 = RWX slot 页：写 slot → 设置窗口寄存器 → 执行 → 快照回 g_after */
__asm__(
    "    .text\n"
    "    .globl replay_exec_one\n"
    "    .type  replay_exec_one,@function\n"
    "replay_exec_one:\n"
    "    addi.d $sp, $sp, -32\n"
    "    st.d   $ra, $sp, 24\n"
    "    st.d   $a1, $sp, 16\n"          /* slot 地址存栈（窗口会覆盖 a1=r5） */
    /* 1. 写 slot（t0/t1 此时还是 C 值，尚未设置窗口） */
    "    st.w   $a0, $a1, 0\n"           /* slot[0..3] = insn；[4..7] = jr $ra */
    "    ibar   0\n"                     /* 取指同步 */
    /* 2. 操作数窗口：r1/r2/r14-r18 = 基址值，r4-r11 = 目的值（r3=sp 不碰；
    *    r13 留作返回点——jirl $ra 会把返回地址写进 r1，若用 ra 链接，
    *    种子中以 $ra 为基址的指令会写到代码区（实测崩因） */
    "    la.local $r1, g_buf+4096\n"
    "    la.local $r2, g_buf+4096\n"
    "    la.local $r14, g_buf+4096\n"
    "    la.local $r15, g_buf+4096\n"
    "    la.local $r16, g_buf+4096\n"
    "    la.local $r17, g_buf+4096\n"
    "    la.local $r18, g_buf+4096\n"
    "    la.local $r4, g_dst+4096\n"
    "    la.local $r5, g_dst+4096\n"
    "    la.local $r6, g_dst+4096\n"
    "    la.local $r7, g_dst+4096\n"
    "    la.local $r8, g_dst+4096\n"
    "    la.local $r9, g_dst+4096\n"
    "    la.local $r10, g_dst+4096\n"
    "    la.local $r11, g_dst+4096\n"
    "    la.local $r13, .Lsnapshot\n"     /* 返回点（slot 尾部 jr $r13） */
    /* 3. 执行：jirl $zero 不链接（r1 保持窗口值），slot 尾 jr $r13 回 */
    "    ld.d   $t0, $sp, 16\n"
    "    jirl   $zero, $t0, 0\n"
    ".Lsnapshot:\n"
    /* 4. 快照窗口寄存器（t0=r12 作临时，非窗口） */
    "    la.local $t0, g_after\n"
    "    st.d   $r1, $t0, 8\n"
    "    st.d   $r2, $t0, 16\n"
    "    st.d   $r4, $t0, 32\n"
    "    st.d   $r5, $t0, 40\n"
    "    st.d   $r6, $t0, 48\n"
    "    st.d   $r7, $t0, 56\n"
    "    st.d   $r8, $t0, 64\n"
    "    st.d   $r9, $t0, 72\n"
    "    st.d   $r10, $t0, 80\n"
    "    st.d   $r11, $t0, 88\n"
    "    st.d   $r13, $t0, 104\n"
    "    st.d   $r14, $t0, 112\n"
    "    st.d   $r15, $t0, 120\n"
    "    st.d   $r16, $t0, 128\n"
    "    st.d   $r17, $t0, 136\n"
    "    st.d   $r18, $t0, 144\n"
    "    ld.d   $ra, $sp, 24\n"
    "    addi.d $sp, $sp, 32\n"
    "    jr     $ra\n"
    "    .size  replay_exec_one, .-replay_exec_one\n"
);
/* ==== END fn=replay_exec_one ==== */

extern void replay_exec_one(unsigned int insn, unsigned long slot);

/* ==== BEGIN fn=ill_diag ==== */
/* SIGILL 诊断：打印 si_code 与 fault pc（fd2），随后带码 42 退出。
 * 用途：区分「rt 未接管（首条 LASX 直落 SIGILL）」与「rt 翻译后重执行失败」。 */
static void ill_put(char *s)
{
    unsigned long n = 0;
    while (s[n]) n++;
    register long a0 asm("$a0") = 2;
    register long a1 asm("$a1") = (long)s;
    register long a2 asm("$a2") = (long)n;
    register long a7 asm("$a7") = 64;      /* __NR_write */
    __asm__ volatile("syscall 0" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
}

static void ill_hex(u64 v)
{
    char b[19];
    int i;
    b[0] = '0'; b[1] = 'x';
    for (i = 0; i < 16; i++) {
        int d = (int)((v >> ((15 - i) * 4)) & 0xf);
        b[2 + i] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
    b[18] = 0;
    ill_put(b);
}

static void ill_diag(int sig, void *info, void *uctx)
{
    u64 pc = *(u64 *)((char *)uctx + PROBE_UCONTEXT_PC);
    u32 code = *(u32 *)((char *)info + 8);   /* siginfo::si_code */
    u64 *gr = (u64 *)((char *)uctx + 184);   /* sc_regs[32] */
    ill_put("[ILL] sig="); ill_hex((u64)sig);
    ill_put(" pc=");       ill_hex(pc);
    ill_put(" si_code=");  ill_hex((u64)code);
    ill_put("\n  slot=");  ill_hex((u64)g_slot);
    ill_put(" r1=");       ill_hex(gr[1]);
    ill_put(" r5=");       ill_hex(gr[5]);
    ill_put(" r12=");      ill_hex(gr[12]);
    ill_put(" r13=");      ill_hex(gr[13]);
    ill_put(" r14=");      ill_hex(gr[14]);
    ill_put("\n  slot[0]="); ill_hex(*(u32 *)g_slot);
    ill_put(" slot[1]=");   ill_hex(*(u32 *)(g_slot + 4));
    ill_put(" slot[2]=");   ill_hex(*(u32 *)(g_slot + 8));
    ill_put(" slot[3]=");   ill_hex(*(u32 *)(g_slot + 12));
    ill_put("\n");
    register long a0 asm("$a0") = 42;
    register long a7 asm("$a7") = 93;      /* __NR_exit */
    __asm__ volatile("syscall 0" : "+r"(a0) : "r"(a7) : "memory");
    for (;;) {}
}
/* ==== END fn=ill_diag ==== */

/* ==== BEGIN fn=fault_skip ==== */
/* 野地址访存（如 xvldx 双基址相加 base+base 溢出）的 SIGSEGV/SIGBUS：
 * pc+4 跳过该指令。指令未生效，GPR 窗口由 trap 恢复，校验照常进行。
 * 装在 rt 之前 → rt_probe_ensure 重装时会把本 handler 保存为 prev（链式，
 * 与 signal_chain 同一机制，已在 box30 验证）。 */
static void fault_skip(int sig, void *info, void *uctx)
{
    (void)sig; (void)info;
    PROBE_UCONTEXT_SKIP4(uctx);
}
/* ==== END fn=fault_skip ==== */

/* ==== BEGIN fn=sys_mprotect ==== */
static long sys_mmap(u64 len, u64 prot, u64 flags, long fd, long off)
{
    register long a0 asm("$a0") = 0;
    register long a1 asm("$a1") = (long)len;
    register long a2 asm("$a2") = (long)prot;
    register long a3 asm("$a3") = (long)flags;
    register long a4 asm("$a4") = fd;
    register long a5 asm("$a5") = off;
    register long a7 asm("$a7") = 222;
    __asm__ volatile("syscall 0" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5), "+r"(a7)
                     : : "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8", "memory");
    return a0;
}
/* ==== END fn=sys_mprotect ==== */

/* ==== BEGIN fn=probe ==== */
int probe(void)
{
    unsigned i, executed = 0;

    /* RWX 槽页：data 段 mprotect+EXEC 被内核拒（-EINVAL），直接 mmap 新页 */
    long slot = sys_mmap(4096, 7 /*RWX*/, 0x22 /*PRIVATE|ANON*/, -1, 0);
    if (slot < 0 && slot > -4096)
        probe_fail('D', 0, 0, 0, (u64)slot);
    g_slot = (u8 *)slot;
    /* jr $r13 编码 = jirl $zero,$r13,0 = 0x4c000000|(13<<5)。
     * （权威：objdump 中 `jr $t0`=0x4c000180、`ret`=0x4c000020；
     *  曾误写 0x034001a0，被执行为 ALU 指令致 pc 滑到 slot+8 SIGILL） */
    *(unsigned int *)(g_slot + 4) = 0x4c0001a0u;   /* jr $r13（返回点） */

    /* SIGILL 诊断 + 野地址访存跳过（覆盖 rt 的 handler，但 rt_probe_ensure
     * 在下次 rt trap 时会重装并把我们保存为 prev，形成链式） */
    probe_install_sig(4, ill_diag, 0, 0);
    probe_install_sig(11, fault_skip, 0, 0);  /* SIGSEGV */
    probe_install_sig(7, fault_skip, 0, 0);   /* SIGBUS */

    u64 base = (u64)(g_buf + 4096);
    u64 dst = (u64)(g_dst + 4096);

    for (i = 0; i < g_replay_seed_n; i++) {
        unsigned insn = g_replay_seeds[i];
        unsigned rj, rk, rd, r;

        if (replay_skip(insn))
            continue;
        /* 位段实测（objdump 权威）：所有格式统一 rd=[4:0]、rj=[9:5]、
         * 第三操作数/移位量=[14:10]（曾按 rd=[14:10] 解析致与 rk 互换：
         * ld.d $a1,$ra,0 被误判 rd=0，把指令自身目标 r5 纳入校验误报 FAIL） */
        rj = (insn >> 5) & 0x1f;
        rk = (insn >> 10) & 0x1f;
        rd = insn & 0x1f;
        if (!win_ok(rj) || !win_ok(rk))
            continue;                       /* 地址/索引寄存器不在窗口：跳过 */
        if (rd == 3 || rd == 12 || rd == 13 || (rd >= 19 && rd <= 31))
            continue;                       /* 不许破坏 sp/asm 临时/返回点/callee-saved */

        probe_mark('a' + (char)(i % 26));   /* 逐条标记：崩点定位种子索引 */
        replay_exec_one(insn, (unsigned long)g_slot);
        executed++;

        /* step 1：除 rd 外窗口寄存器必须被 trap 恢复 */
        for (r = 1; r <= 18; r++) {
            u64 expect;
            if (!win_ok(r) || r == 3)
                continue;                   /* r3=sp 不快照 */
            if (r == rd)
                continue;                   /* rd 是指令自身的写目标 */
            expect = (r == 1 || r == 2 || r >= 14) ? base : dst;
            if (g_after[r] != expect)
                probe_fail('G', 1, r, expect, g_after[r]);
        }
    }

    /* step 2：过滤器自检——可回放条数太少说明黑名单过头（假绿防护） */
    if (executed < 20)
        probe_fail('D', 2, executed, 20, executed);

    return 0;
}
/* ==== END fn=probe ==== */
