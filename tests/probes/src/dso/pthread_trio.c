/* SPDX-License-Identifier: MIT
 *
 * dso/pthread_trio.c — 真实 pthread_create 多线程三连探针
 *
 * 覆盖 musl/glibc 差异面中「pthread_create（clone flags / TLS 设置）」：
 * 现有 mt_* 探针用自造 probe_clone（不走 libc 线程栈/TLS 初始化），
 * 本探针用**真实 pthread**（musl 的 pthread_create 实现 TLS 在线程栈顶、
 * glibc 的独立 TLS 块），两线程并发跑三连并逐字节校验落点——验证
 * musl/glibc 线程创建路径下 $tp/TLS 与 trap 恢复链正确。
 *
 * 双编译：
 *   glibc: gcc -pthread（产物 build/probes/vec_pthread_trio）
 *   musl:  musl-gcc -pthread（make probes-musl，产物 vec_pthread_trio_musl）
 * 三连为内联 asm（不依赖 .so），两 libc 共用同一源码。
 */
#define PROBE_NO_ENTRY
#include <stdint.h>
#include <pthread.h>
#include "probe_c.h"

#define ROUNDS 2048
#define NTHREADS 2

static uint64_t g_buf[NTHREADS][16] PROBE_ALIGN32;
static volatile u32 g_err;

/* ==== BEGIN fn=worker ==== */
static void *worker(void *arg)
{
    unsigned id = (unsigned)(unsigned long)arg;
    uint64_t *buf = g_buf[id];
    unsigned r, k, b;

    for (r = 0; r < ROUNDS; r++) {
        for (k = 0; k < 16; k++)
            buf[k] = 0xAAAAAAAAAAAAAAAAull;

        __asm__ volatile(
            "move   $a0, %0\n\t"
            "li.d   $s2, 6\n\t"
            "add.d  $a1, $a0, $s2\n\t"
            "xvldi  $xr0, 0\n\t"
            "xvstx  $xr0, $a0, $s2\n\t"
            "xvst   $xr0, $a1, 32\n\t"
            :
            : "r"(buf)
            : "$a0", "$a1", "$s2", "$xr0", "memory");

        for (k = 0; k < 16; k++) {
            u64 word = buf[k];
            for (b = 0; b < 8; b++) {
                u64 addr = (u64)k * 8 + b;
                u8 want = (addr >= 6 && addr < 70) ? 0 : 0xaa;
                u8 got = (u8)(word >> (b * 8));
                if (got != want) {
                    g_err = 1;
                    probe_fail('D', 1, k * 8 + b, want, got);
                }
            }
        }
    }
    return 0;
}
/* ==== END fn=worker ==== */

int main(void)
{
    pthread_t th[NTHREADS];
    unsigned i;

    probe_mark('A');
    probe_mark('1');

    for (i = 0; i < NTHREADS; i++) {
        if (pthread_create(&th[i], 0, worker, (void *)(unsigned long)i) != 0)
            probe_fail('D', 0, i, 0, 0xffff);
    }
    for (i = 0; i < NTHREADS; i++)
        pthread_join(th[i], 0);

    if (g_err)
        probe_fail('D', 2, 0, 0, g_err);
    probe_mark('P');
    probe_exit(0);
    return 0;
}
