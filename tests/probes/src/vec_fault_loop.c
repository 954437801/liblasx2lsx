/* vec_fault_loop.c — 验证 rt_fault_probe 循环保护（loop-skip）。
 *
 * 现场 Panic#2 机制：handler dump 后链式给"不处理直接 return"的前序
 * handler（crashpad）→ 恢复原现场 → 同一指令重演 → 17 次同 pc fault
 * → 内核 Fatal exception。本探针模拟该场景：
 *   1. 自装 SIGSEGV handler = 直接 return（模拟 crashpad 不处理行为）；
 *   2. 执行 lasx 指令触发 rt_probe_ensure → rt_fault_probe 装上并链到
 *      本 handler（rt_prev_sa）；
 *   3. 故意触发必然重复 fault 的指令（写只读低地址，同 pc 重演）；
 *   4. 预期：第 3 次同 pc 进入 rt_fault_probe 时 hits>=3 → 改写
 *      ucontext pc(+4) 跳过陷阱指令 → 恢复后不再重演 → 探针存活到
 *      后续代码（打印 SURVIVED）。
 * 若 loop-skip 失效：重演循环 → >=5 次 → rt_fault_die 进程终止
 * （rc=139，绝无内核 panic）——两种结局都优于现场 panic。
 */
#define PROBE_NO_ENTRY 1
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* 模拟 crashpad：收到 SIGSEGV 直接返回，不修现场 → 恢复即重演。 */
static volatile int g_segv_hits = 0;
static void just_return(int sig, siginfo_t *info, void *uctx)
{
    (void)sig;
    (void)info;
    (void)uctx;
    g_segv_hits++;
}

static void on_marker(char c)
{
    ssize_t w = write(3, &c, 1);
    (void)w;
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = just_return;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER; /* NODEFER 与 rt probe 同款：允许嵌套 */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);

    /* 一段 lasx 三连：触发 rt_init → rt_fault_probe_install（链到 just_return）。 */
    {
        volatile unsigned char buf[128];
        int i;
        for (i = 0; i < 128; i++)
            buf[i] = (unsigned char)(0xA0 + i);
        __asm__ volatile(
            "move $a0, %0\n\t"
            "xvldi $xr0, 0\n\t"
            "xvst $xr0, $a0, 6\n\t"
            : : "r"(buf) : "a0", "memory", "$xr0");
    }

    /* 必然 fault：写地址 0x10（对齐低地址无映射）。同 pc 每次重演。 */
    *(volatile unsigned char *)0x10 = 0x42;

    /* 到这里 = loop-skip 生效（pc+4 跳过了 fault store）。
     * 若没跳过则此处已被覆盖重演，永远到不了。 */
    on_marker('A');
    fprintf(stderr, "SURVIVED loop-skip, segv_hits=%d\n", g_segv_hits);
    on_marker('1');
    on_marker('P');
    return 0;
}
