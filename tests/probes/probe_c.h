/* SPDX-License-Identifier: MIT
 *
 * probe_c.h — C 版探针协议（与 probe_common.h 的 .S 版标记/失败记录完全兼容）
 *
 * 用途：算术/浮点/转换/装换类指令的「标量参考 vs 向量执行」自校验。
 * 期望值全部由 C 标量运算在运行时算出，不需要手写常量，便于批量扩展。
 *
 * 约束：-nostdlib 静态、ET_EXEC、只走 write(3)/exit_group；不引 libc、不用结构体赋值。
 *
 * 标记（fd=3）：'A' 启动；'1' 用例开始；'P' PASS；
 *   'F' + 24B：[0]='F' [1]=kind('D'/'G') [2]=step [3]=idx低8位
 *             [4..7]=idx(32位小端) [8..15]=期望 [16..23]=实际
 *
 * 每个探针 TU 实现 int probe(void)：返回 0 表示通过，其它走 FAIL 记录后退出。
 */
#ifndef PROBE_C_H
#define PROBE_C_H

typedef unsigned char u8;
typedef signed char i8;
typedef unsigned short u16;
typedef signed short i16;
typedef unsigned int u32;
typedef signed int i32;
typedef unsigned long u64;
typedef signed long i64;

#if __SIZEOF_LONG__ != 8
#error "probe_c.h requires LP64"
#endif

#define PROBE_ALIGN32 __attribute__((aligned(32)))
#define PROBE_USED __attribute__((used))
#define PROBE_NOINLINE __attribute__((noinline))

/* 24 字节失败记录，字段布局与 .S 版 EXP/FAIL 宏完全一致 */
struct probe_rec {
    char tag;
    char kind;
    char step;
    char idx8;
    u32 idx32;
    u64 pre;
    u64 post;
} __attribute__((packed));

static struct probe_rec g_probe_rec;
static char g_probe_ch;

static PROBE_NOINLINE void probe_mark(char ch)
{
    g_probe_ch = ch;
    register long a0 asm("$a0") = 3;
    register long a1 asm("$a1") = (long)&g_probe_ch;
    register long a2 asm("$a2") = 1;
    register long a7 asm("$a7") = 64;
    /* clobber $t0-$t8：现场内核 syscall 返回会清零 caller-saved t 寄存器，
     * 不声明时 GCC 可能把跨 syscall 的值错留在 t 寄存器上（QEMU 不清零，
     * 现场才暴露）。 */
    __asm__ volatile("syscall 0" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7)
                     : "memory", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8");
}

static PROBE_NOINLINE void probe_exit(int code)
{
    register long a0 asm("$a0") = code;
    register long a7 asm("$a7") = 94;
    __asm__ volatile("syscall 0" : : "r"(a0), "r"(a7)
                     : "memory", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8");
    __builtin_unreachable();
}

/* 写一条失败记录并退出（idx 用 32 位，跨页偏移不截断） */
static PROBE_NOINLINE void probe_fail(int kind, int step, unsigned idx, u64 expect, u64 actual)
{
    g_probe_rec.tag = 'F';
    g_probe_rec.kind = (char)kind;
    g_probe_rec.step = (char)step;
    g_probe_rec.idx8 = (char)idx;
    g_probe_rec.idx32 = idx;
    g_probe_rec.pre = expect;
    g_probe_rec.post = actual;
    register long a0 asm("$a0") = 3;
    register long a1 asm("$a1") = (long)&g_probe_rec;
    register long a2 asm("$a2") = 24;
    register long a7 asm("$a7") = 64;
    __asm__ volatile("syscall 0" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7)
                     : "memory", "$t0", "$t1", "$t2", "$t3", "$t4", "$t5", "$t6", "$t7", "$t8");
    probe_exit(1);
}

/* 数据错：idx 为缓冲内偏移（字节） */
#define CHECK_D(step, idx, expect, actual)                                        \
    do {                                                                          \
        u64 _e = (u64)(expect), _a = (u64)(actual);                               \
        if (_e != _a) probe_fail('D', (step), (unsigned)(idx), _e, _a);           \
    } while (0)

/* 逐 qword 比较内存：期望数组 vs 实际数组，失败时报 qword 偏移 */
#define CHECK_QWORDS(step, out, ref, nq, stride)                                  \
    do {                                                                          \
        for (unsigned _i = 0; _i < (nq); _i++) {                                  \
            u64 _e = ((const u64 *)(ref))[_i];                                    \
            u64 _a = ((const u64 *)(out))[_i];                                    \
            if (_e != _a) probe_fail('D', (step), (unsigned)(_i * (stride)), _e, _a); \
        }                                                                         \
    } while (0)

int probe(void);

/* PROBE_NO_ENTRY：动态链接变体（crt 提供 main，由调用方自行写
 * 'A'/'1'/'P' 序列），跳过 _start 包装。 */
#ifndef PROBE_NO_ENTRY
void _start(void)
{
    probe_mark('A');
    probe_mark('1');
    if (probe() == 0) {
        probe_mark('P');
        probe_exit(0);
    }
    /* 未带记录的失败（如参考自身不一致）统一落到 step=0 */
    probe_fail('D', 0, 0, 0, 0);
}
#endif

#endif /* PROBE_C_H */
